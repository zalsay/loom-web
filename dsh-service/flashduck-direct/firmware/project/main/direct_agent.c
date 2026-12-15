#include "direct_agent.h"
#include "duck_port.h"
#include "direct_app.h"
#include "direct_pairing.h"
#include "direct_turn.h"
#include "direct_wifi.h"
#include "direct_wifi_link.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
/* No account model token. Model authorization uses the persisted pairing identity. */
static const char tag[]="duck_ai";
static duck_ai_config_t owner;
/* Not passed to the model provider. No fallback to another audience or API key. */
static char edu_token[DUCK_TOKEN_MAX + 1];
static atomic_int status=ATOMIC_VAR_INIT(DUCK_AGENT_STARTING);
static atomic_flag started=ATOMIC_FLAG_INIT;
static direct_wifi_link_t link_state;

static bool get_str(nvs_handle_t h,const char *key,char *out,size_t capacity)
{
    size_t n=capacity;
    return nvs_get_str(h,key,out,&n)==ESP_OK && n>1 && n<=capacity && strnlen(out,n)==n-1;
}

static bool token_shape(const char *s)
{
    /* Structural check only. The server verifies signature, audience and expiry. */
    unsigned dots=0; size_t segment=0;
    for (const unsigned char *p=(const unsigned char *)s; *p; ++p) {
        if (*p=='.') { if (!segment || ++dots>2) return false; segment=0; }
        else if ((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') ||
                 (*p>='0' && *p<='9') || *p=='_' || *p=='-') ++segment;
        else return false;
    }
    return dots==2 && segment!=0;
}

static bool read_settings(void)
{
    direct_wifi_config_t wifi;
    const esp_err_t load=direct_wifi_load(&wifi);
    if (load!=ESP_OK) {
        ESP_LOGW(tag,"Wi-Fi profile unavailable: %s",esp_err_to_name(load));
        return false;
    }
    memcpy(owner.ssid, wifi.ssid, sizeof(owner.ssid));
    memcpy(owner.psk, wifi.password, sizeof(owner.psk));
    direct_wifi_clear(&wifi, sizeof(wifi));

    nvs_handle_t h;
    if (nvs_open_from_partition(DIRECT_AGENT_PARTITION,DIRECT_AGENT_NAMESPACE,NVS_READONLY,&h)!=ESP_OK) return true;
    if (!get_str(h,"edu_token",edu_token,sizeof(edu_token)) || !token_shape(edu_token))
        memset(edu_token,0,sizeof(edu_token));
    nvs_close(h);
    return true;
}

static bool configure_model_identity(void)
{
    unsigned char key[DUCK_BOARD_KEY_BYTES];
    if (!direct_pairing_identity_init() || !direct_pairing_copy_key(key)) return false;
    duck_board_key_encode(key,owner.board_key_hex);
    direct_wifi_clear(key,sizeof(key));
    return true;
}

direct_agent_state_t direct_agent_state(void) {return (direct_agent_state_t)atomic_load(&status);}

static void wifi_event(void *ctx,esp_event_base_t base,int32_t id,void *data)
{
    (void)ctx;
    if (base==IP_EVENT && id==IP_EVENT_STA_GOT_IP) {
        if (direct_wifi_link_got_ip(&link_state)) ESP_LOGI(tag,"Wi-Fi address assigned");
    } else if (base==IP_EVENT && id==IP_EVENT_STA_LOST_IP) {
        direct_wifi_link_lost_ip(&link_state);
        if (!direct_wifi_link_online(&link_state)) direct_pairing_online(false);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_START) {
        atomic_store(&link_state.phase,DIRECT_LINK_DOWN);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_CONNECTED) {
        atomic_store(&link_state.phase,DIRECT_LINK_DHCP);
        ESP_LOGI(tag,"Wi-Fi associated; waiting for an address");
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED) {
        atomic_store(&link_state.phase,DIRECT_LINK_DOWN);
        direct_pairing_online(false);
        const wifi_event_sta_disconnected_t *event=data;
        if (event) ESP_LOGW(tag,"Wi-Fi disconnected (reason %u)",(unsigned)event->reason);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_STOP) {
        atomic_store(&link_state.phase,DIRECT_LINK_STOPPED);
        direct_pairing_online(false);
    }
}

static esp_err_t start_station(void)
{
    /* This boot has exactly one radio owner: there is no fallback SoftAP, BLE,
     * discovery, WS server, OTA or incoming network listener in AI mode. */
    esp_log_level_set("wifi",ESP_LOG_NONE);
    esp_log_level_set("wifi_init",ESP_LOG_WARN);
    esp_log_level_set("HTTP_CLIENT",ESP_LOG_WARN);
    esp_err_t e=esp_netif_init(); if(e!=ESP_OK)return e;
    e=esp_event_loop_create_default(); if(e!=ESP_OK)return e;
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();init.nvs_enable=0;
    e=esp_wifi_init(&init); if(e!=ESP_OK)return e;
    esp_netif_config_t nc=ESP_NETIF_DEFAULT_WIFI_STA(); esp_netif_t *netif=esp_netif_new(&nc);
    if(!netif)return ESP_ERR_NO_MEM;
    if ((e=esp_netif_attach_wifi_station(netif))!=ESP_OK ||
        (e=esp_wifi_set_default_wifi_sta_handlers())!=ESP_OK ||
        (e=esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL))!=ESP_OK ||
        (e=esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL))!=ESP_OK ||
        (e=esp_wifi_set_storage(WIFI_STORAGE_RAM))!=ESP_OK ||
        (e=esp_wifi_set_mode(WIFI_MODE_STA))!=ESP_OK) return e;
    wifi_config_t sta={0};
    memcpy(sta.sta.ssid,owner.ssid,strlen(owner.ssid));
    memcpy(sta.sta.password,owner.psk,strlen(owner.psk));
    sta.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
    sta.sta.pmf_cfg.capable=true;
    e=esp_wifi_set_config(WIFI_IF_STA,&sta);
    if(e==ESP_OK)e=esp_wifi_start();
    return e;
}

static bool start_usb(void)
{
    /* Keep the stock USB console. IDF v6.0.1's nonblocking VFS checks its RX ring. */
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t usb = {.rx_buffer_size=1024,.tx_buffer_size=1024};
        if (usb_serial_jtag_driver_install(&usb)!=ESP_OK) return false;
    }
    usb_serial_jtag_vfs_use_driver();
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);
    const int flags=fcntl(STDIN_FILENO,F_GETFL,0);
    return flags>=0 && fcntl(STDIN_FILENO,F_SETFL,flags|O_NONBLOCK)==0;
}

static void runtime_worker(void *unused)
{
    (void)unused;
    if (!read_settings()) {
        atomic_store(&status,DUCK_AGENT_NEED_CONFIG);
        ESP_LOGW(tag,"Configure Wi-Fi on the local settings page; voice escape remains available");
        vTaskDelete(NULL); return;
    }
    esp_err_t e=start_station();
    if(e!=ESP_OK) {
        atomic_store(&status,DUCK_AGENT_ERROR); ESP_LOGE(tag,"Wi-Fi startup failed: %s",esp_err_to_name(e));
        vTaskDelete(NULL);return;
    }
    if(direct_pairing_start()!=ESP_OK) ESP_LOGW(tag,"Pairing worker unavailable");
    bool identity_attempted=false, identity_ready=false, agent_ready=false, usb_ready=false;
    bool overflow=false, time_started=false;
    char line[5+DUCK_USB_TEXT_MAX+1];size_t len=0;
    for (;;) {
        if (direct_wifi_link_claim(&link_state,esp_timer_get_time())) {
            /* Reconnect only the radio, never replay a conversation turn. */
            e=esp_wifi_connect();
            if(e!=ESP_OK) {
                direct_wifi_link_rejected(&link_state);
                ESP_LOGW(tag,"Wi-Fi connect request failed: %s",esp_err_to_name(e));
            }
        }
        if (direct_wifi_link_online(&link_state) && !time_started) {
            esp_sntp_config_t sc=ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            e=esp_netif_sntp_init(&sc);
            time_started=e==ESP_OK;
            if(!time_started) {atomic_store(&status,DUCK_AGENT_ERROR);ESP_LOGE(tag,"Time sync init failed: %s",esp_err_to_name(e));vTaskDelete(NULL);return;}
            ESP_LOGI(tag,"Waiting for network time");
        }
        /* The pairing worker and both model paths must see the same committed key.
         * Don't generate a key until Wi-Fi is running (hardware RNG entropy). */
        if (!identity_attempted && direct_wifi_link_online(&link_state) && time_started && time(NULL)>1704067200) {
            identity_attempted=true;
            identity_ready=configure_model_identity();
            if (!identity_ready) ESP_LOGE(tag,"Device identity unavailable; pairing and model requests disabled");
            else {
                if (direct_wifi_link_online(&link_state)) direct_pairing_online(true);
                agent_ready=duck_port_start(&owner)==ESP_OK;
                if (!agent_ready) ESP_LOGW(tag,"Agent startup failed; device pairing still works");
                else {
                    direct_turn_init(edu_token);
                    usb_ready=start_usb();
                    if (!usb_ready) ESP_LOGW(tag,"USB console unavailable; wake voice requests still work");
                    else puts("duck.ai: chat <text> or talk uses the linked account. Optional edu-api token: listen = ASR + Agent, speak = read last reply. Requests may incur charges.");
                }
            }
        }
        const bool online=direct_wifi_link_online(&link_state) && time_started && time(NULL)>1704067200;
        direct_pairing_online(online && identity_ready);
        if (agent_ready) direct_turn_tick(online);
        atomic_store(&status,!online ? DUCK_AGENT_CONNECTING :
                             !agent_ready ? DUCK_AGENT_ERROR :
                             direct_turn_failed() ? DUCK_AGENT_TURN_ERROR : DUCK_AGENT_READY);
        char packet[96]; ssize_t got=usb_ready?read(STDIN_FILENO,packet,sizeof(packet)):0;
        for (ssize_t i=0;i<got;i++) {
            unsigned char c=(unsigned char)packet[i];
            if (c=='\n' || c=='\r') {
                if (len || overflow) {line[len]=0;direct_turn_line(line,overflow,online);}
                len=0;overflow=false;
            } else if(c<32 || c==127 || len>=sizeof(line)-1) overflow=true;
            else if(!overflow)line[len++]=(char)c;
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

esp_err_t direct_agent_start(void)
{
    if(atomic_flag_test_and_set(&started))return ESP_ERR_INVALID_STATE;
    atomic_store(&status,DUCK_AGENT_STARTING);
    if(xTaskCreate(runtime_worker,"duck_ai_io",6144,NULL,3,NULL)!=pdPASS) {
        atomic_store(&status,DUCK_AGENT_ERROR);return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
