#include <stdio.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "direct_app.h"
#include "direct_ble.h"
#include "direct_display.h"
#include "direct_hotspot.h"
#include "direct_mode.h"
#include "direct_motion.h"
#include "direct_web.h"

#define BOOT_GPIO GPIO_NUM_0
#define NECK_GPIO GPIO_NUM_7
#define KEY_PARTITION "duck_keys"
#define CALIBRATION_NS "duck_direct"
#define SETTINGS_NS "direct_v1"
#define PEER_KEY "peer"
#define RECOVERY_HOLD_MS 5000u
#define DEBOUNCE_MS 60u
#define RESTART_DELAY_MS 1500u
#define PWM_RESOLUTION LEDC_TIMER_14_BIT
#define PWM_PERIOD_US 20000u

static const char *const TAG = "flashduck_direct";
static SemaphoreHandle_t guard;
static TaskHandle_t motion_task;
static direct_mode_state_t state;
static direct_calibration_t calibration;
static nvs_handle_t settings;
static uint64_t restart_at;
static uint16_t current_pulse, target_pulse;
static bool armed, busy, fault;

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000u;
}

static void state_lock(void) { xSemaphoreTake(guard, portMAX_DELAY); }
static void state_unlock(void) { xSemaphoreGive(guard); }

static void set_restart(uint64_t delay_ms)
{
    state.mode = DIRECT_RESTARTING;
    armed = false;
    restart_at = now_ms() + delay_ms;
}

bool direct_app_move(uint8_t direction)
{
    uint16_t pulse;
    state_lock();
    const bool accept = direct_mode_can_move(&state) && armed && !busy && !fault &&
                        gpio_get_level(BOOT_GPIO) != 0 && direct_target(&calibration, direction, &pulse);
    if (accept) {
        busy = true;
        target_pulse = pulse;
    }
    state_unlock();
    if (accept) xTaskNotifyGive(motion_task);
    return accept;
}

esp_err_t direct_app_begin_pairing(uint32_t *passkey)
{
    if (!passkey) return ESP_ERR_INVALID_ARG;
    state_lock();
    const bool start = direct_mode_start_pairing(&state, now_ms(), !busy);
    const uint32_t code = start ? esp_random() % UINT32_C(1000000) : 0;
    state_unlock();
    if (!start) return ESP_ERR_INVALID_STATE;

    /* AP is already on, so Wi-Fi supplies entropy for the temporary passkey. */
    const esp_err_t err = direct_ble_start(true, code);
    if (err != ESP_OK) {
        state_lock();
        if (state.mode == DIRECT_PAIRING) set_restart(RESTART_DELAY_MS);
        state_unlock();
        return err;
    }
    *passkey = code;
    return ESP_OK;
}

esp_err_t direct_app_pair_complete(const uint8_t peer_id[7])
{
    state_lock();
    if (!direct_mode_can_commit(&state, now_ms(), peer_id)) {
        state_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = nvs_set_blob(settings, PEER_KEY, peer_id, DIRECT_PEER_ID_SIZE);
    if (err == ESP_OK) err = nvs_commit(settings);
    if (err == ESP_OK) {
        set_restart(RESTART_DELAY_MS);
    } else {
        ESP_LOGE(TAG, "Cannot save BLE mode: %s", esp_err_to_name(err));
    }
    state_unlock();
    return err;
}

bool direct_app_peer_allowed(const uint8_t peer_id[7])
{
    state_lock();
    const bool allowed = direct_mode_peer_allowed(&state, peer_id);
    state_unlock();
    return allowed;
}

static uint32_t pulse_duty(uint16_t pulse)
{
    return ((uint32_t)pulse * (UINT32_C(1) << PWM_RESOLUTION) + PWM_PERIOD_US / 2) / PWM_PERIOD_US;
}

static esp_err_t start_pwm(uint16_t initial_pulse)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = PWM_RESOLUTION,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 50,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num = NECK_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = pulse_duty(initial_pulse),
        .hpoint = 0,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err == ESP_OK) err = ledc_channel_config(&channel);
    return err;
}

static void motion_worker(void *arg)
{
    (void)arg;
    bool attached = false;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        state_lock();
        const uint16_t from = current_pulse, to = target_pulse;
        state_unlock();
        esp_err_t err = ESP_OK;
        if (!attached) {
            err = start_pwm(from);
            attached = (err == ESP_OK);
        }
        for (unsigned step = 1; err == ESP_OK && from != to && step <= DIRECT_MOVE_STEPS; ++step) {
            /* One extra tick prevents a shortened first period at a tick boundary. */
            vTaskDelay(pdMS_TO_TICKS(DIRECT_STEP_MS) + 1);
            const uint16_t pulse = direct_interpolate(from, to, step);
            err = ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pulse_duty(pulse), 0);
        }
        if (err != ESP_OK) {
            (void)ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
            ESP_LOGE(TAG, "PWM fault; motion locked until reboot: %s", esp_err_to_name(err));
        }
        state_lock();
        if (err == ESP_OK) current_pulse = to;
        else { fault = true; armed = false; }
        busy = false;
        state_unlock();
    }
}

static void handle_button_release(uint64_t held_ms)
{
    state_lock();
    if (state.mode == DIRECT_BLE && held_ms >= RECOVERY_HOLD_MS && !busy) {
        esp_err_t err = nvs_erase_key(settings, PEER_KEY);
        if (err == ESP_OK) err = nvs_commit(settings);
        if (err == ESP_OK) set_restart(150);
        else ESP_LOGE(TAG, "Cannot clear BLE mode: %s", esp_err_to_name(err));
    } else if (held_ms >= DEBOUNCE_MS && held_ms < RECOVERY_HOLD_MS && !busy && !fault &&
               direct_mode_can_move(&state) && direct_calibration_valid(&calibration)) {
        armed = true;
        ESP_LOGI(TAG, "Neck controls armed");
    }
    state_unlock();
}

static void button_and_watchdog(void *arg)
{
    (void)arg;
    bool first_release = false, pressed = false;
    uint64_t since = 0;
    for (;;) {
        const bool down = gpio_get_level(BOOT_GPIO) == 0;
        const uint64_t now = now_ms();
        if (!first_release) {
            first_release = !down; /* A button held across startup never arms the motor. */
        } else if (down && !pressed) {
            since = now;
            pressed = true;
        } else if (!down && pressed) {
            handle_button_release(now - since);
            pressed = false;
        }
        state_lock();
        if (direct_mode_pairing_expired(&state, now)) set_restart(150);
        const bool restart = state.mode == DIRECT_RESTARTING && !down && !busy && now >= restart_at;
        state_unlock();
        if (restart) esp_restart();
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
    }
}

static void load_calibration(void)
{
    if (nvs_flash_init_partition(KEY_PARTITION) != ESP_OK) return;
    nvs_handle_t h;
    if (nvs_open_from_partition(KEY_PARTITION, CALIBRATION_NS, NVS_READONLY, &h) != ESP_OK) return;
    direct_calibration_t c;
    if (nvs_get_u16(h, "center_us", &c.center_us) == ESP_OK &&
        nvs_get_u16(h, "left_us", &c.left_us) == ESP_OK &&
        nvs_get_u16(h, "right_us", &c.right_us) == ESP_OK && direct_calibration_valid(&c)) {
        calibration = c;
        current_pulse = c.center_us;
    }
    nvs_close(h);
}

static esp_err_t start_ap(void)
{
    uint8_t mac[6];
    esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    if (err != ESP_OK) return err;
    char ssid[32];
    snprintf(ssid, sizeof(ssid), "FlashDuck-%02X%02X%02X", mac[3], mac[4], mac[5]);
    err = esp_netif_init();
    if (err == ESP_OK) err = esp_event_loop_create_default();
    if (err == ESP_OK) err = direct_web_start(ssid, DIRECT_HOTSPOT_PASSWORD);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "AP SSID: %s; open http://" DIRECT_HOTSPOT_HOST "/", ssid);
        /* The LCD is informational: losing it must not restart the network or arm motion. */
        const esp_err_t display = direct_display_ap(ssid, DIRECT_HOTSPOT_PASSWORD);
        if (display != ESP_OK) ESP_LOGW(TAG, "AP screen unavailable: %s", esp_err_to_name(display));
    }
    return err;
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_OK) err = nvs_open(SETTINGS_NS, NVS_READWRITE, &settings);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Persistent storage unavailable; no erase attempted: %s", esp_err_to_name(err));
        return;
    }
    uint8_t peer[DIRECT_PEER_ID_SIZE];
    size_t peer_size = sizeof(peer);
    err = nvs_get_blob(settings, PEER_KEY, peer, &peer_size);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "Invalid BLE mode record; refusing to activate either transport: %s", esp_err_to_name(err));
        return;
    }
    if (err == ESP_OK && (peer_size != sizeof(peer) || !direct_peer_id_valid(peer))) {
        ESP_LOGE(TAG, "Invalid BLE identity record; refusing to activate either transport");
        return;
    }
    direct_mode_init(&state, err == ESP_OK ? peer : NULL);
    load_calibration();
    if (!direct_calibration_valid(&calibration)) ESP_LOGW(TAG, "Missing or invalid neck calibration; motion disabled");
    const gpio_config_t input = {
        .pin_bit_mask = UINT64_C(1) << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    guard = xSemaphoreCreateMutex();
    if (!guard || gpio_config(&input) != ESP_OK ||
        xTaskCreate(motion_worker, "neck_pwm", 3072, NULL, 5, &motion_task) != pdPASS ||
        xTaskCreate(button_and_watchdog, "duck_button", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Control tasks unavailable; no transport started");
        return;
    }
    if (state.mode == DIRECT_BLE) {
        err = direct_ble_start(false, 0);
        const esp_err_t display = direct_display_ble();
        if (display != ESP_OK) ESP_LOGW(TAG, "BLE mode screen unavailable: %s", esp_err_to_name(display));
    } else {
        err = start_ap();
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "Control transport initialization failed: %s", esp_err_to_name(err));
}
