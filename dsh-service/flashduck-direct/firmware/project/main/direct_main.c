#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "driver/ledc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "direct_app.h"
#include "direct_agent.h"
#include "direct_ble.h"
#include "direct_chromecast_input.h"
#include "direct_display.h"
#include "direct_hotspot.h"
#include "direct_mode.h"
#include "direct_motion.h"
#include "direct_pairing.h"
#include "direct_responses_voice.h"
#include "direct_tts.h"
#include "direct_turn.h"
#include "direct_web.h"
#include "direct_voice.h"
#include "direct_voice_test.h"

#define BOOT_GPIO GPIO_NUM_0
#define NECK_GPIO GPIO_NUM_7
#define KEY_PARTITION "duck_keys"
#define CALIBRATION_NS "duck_direct"
#define SETTINGS_NS "direct_v1"
#define BOOT_MODE_KEY "boot_mode" /* Separate from the retired one-shot next_mode key. */
#define RECOVERY_HOLD_MS 5000u
#define BLE_PAIR_HOLD_MS 2000u
#define DEBOUNCE_MS 60u
#define RECOVERY_RESTART_DELAY_MS 150u
#define WEB_RESTART_DELAY_MS 1000u
#define PWM_RESOLUTION LEDC_TIMER_14_BIT
#define PWM_PERIOD_US 20000u

static const char *const TAG = "flashduck_direct";
static SemaphoreHandle_t guard;
static TaskHandle_t motion_task;
static direct_mode_t mode;
static direct_calibration_t calibration;
static nvs_handle_t settings;
static uint64_t restart_at;
static uint16_t current_pulse, target_pulse;
static uint8_t motion_plan[DIRECT_REMOTE_PLAN_MAX] = {0};
static uint8_t motion_plan_count, motion_plan_index;
static bool armed, busy, fault;
static bool voice_test_boot; /* Set only before the control tasks start. */
static char ap_ssid[32];

static bool start_config_usb(void)
{
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = {.rx_buffer_size = 256, .tx_buffer_size = 256};
        if (usb_serial_jtag_driver_install(&config) != ESP_OK) return false;
    }
    usb_serial_jtag_vfs_use_driver();
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);
    const int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    return true;
}

static void config_usb_worker(void *arg)
{
    (void)arg;
    char line[16];
    size_t used = 0;
    for (;;) {
        char chunk[32];
        const ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
        if (n > 0) {
            for (ssize_t i = 0; i < n; ++i) {
                const unsigned char c = (unsigned char)chunk[i];
                if (c == '\n' || c == '\r') {
                    line[used] = 0;
                    if (!strcmp(line, "ai")) {
                        const bool accepted = direct_app_start_ai(false);
                        puts(accepted ? "duck.mode: switching to AI" : "duck.error: AI switch unavailable");
                        if (accepted) { fflush(stdout); vTaskDelete(NULL); return; }
                    } else if (used) {
                        puts("duck.error: use ai");
                    }
                    used = 0;
                } else if (c >= 32 && c != 127) {
                    if (used < sizeof(line) - 1) line[used++] = (char)c;
                    else used = 0;
                }
            }
            fflush(stdout);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000u;
}

static void state_lock(void) { xSemaphoreTake(guard, portMAX_DELAY); }
static void state_unlock(void) { xSemaphoreGive(guard); }

/* No CAM drivetrain has been verified/calibrated. Leave the backend and
 * its independent physical enable unset. A future backend must be nonblocking,
 * enforce the absolute cutoff independently of the LCD task and fail OFF. */
static struct drive_control {
    bool (*apply)(direct_drive_t command, uint64_t cutoff_ms);
    bool enabled;
    direct_drive_t active;
    uint64_t cutoff_ms, restart_after_ms;
} drive;

enum { DRIVE_PULSE_MS = 200, DRIVE_REST_MS = 250 };

static void drive_stop_locked(uint64_t now)
{
    if (drive.active == DIRECT_DRIVE_STOP) return;
    if (!drive.apply || !drive.apply(DIRECT_DRIVE_STOP, 0)) {
        fault = true; /* Keep retrying STOP; never start another movement. */
        armed = false;
        return;
    }
    drive.active = DIRECT_DRIVE_STOP;
    drive.restart_after_ms = now + DRIVE_REST_MS;
}

static void drive_watchdog_locked(uint64_t now, bool boot_down)
{
    if (boot_down || !drive.enabled || !armed || fault || busy || mode != DIRECT_AI || now >= drive.cutoff_ms)
        drive_stop_locked(now);
}

static void set_restart(uint64_t delay_ms)
{
    drive_stop_locked(now_ms());
    mode = DIRECT_RESTARTING;
    armed = false;
    restart_at = now_ms() + delay_ms;
}

static esp_err_t save_boot_choice(uint8_t choice)
{
    const esp_err_t err = nvs_set_u8(settings, BOOT_MODE_KEY, choice);
    return err == ESP_OK ? nvs_commit(settings) : err;
}

static bool needs_recovery(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON:
    case ESP_RST_EXT:
    case ESP_RST_SW:
    case ESP_RST_DEEPSLEEP:
    case ESP_RST_USB:
    case ESP_RST_JTAG:
        return false;
    default: /* Panic, watchdog, unstable power, CPU lockup or unknown. */
        return true;
    }
}

static direct_mode_t load_boot_mode(esp_reset_reason_t reason)
{
    uint8_t saved = DIRECT_AP;
    const esp_err_t read = nvs_get_u8(settings, BOOT_MODE_KEY, &saved);
    if (read != ESP_OK && read != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "Cannot read remembered mode, using configuration: %s", esp_err_to_name(read));
    }
    const direct_mode_t remembered = read == ESP_OK ? direct_mode_boot(saved) : DIRECT_AP;
    const bool recovery = needs_recovery(reason);
    const direct_mode_t initial = recovery ? DIRECT_AP : remembered;
    voice_test_boot = initial == DIRECT_AI && saved == DIRECT_BOOT_AI_VOICE_TEST;
    if (remembered == DIRECT_AI && (recovery || voice_test_boot)) {
        /* Latch recovery until explicit re-entry; otherwise consume the test
         * hint but retain AI. Only this one NVS byte is ever touched. */
        const esp_err_t err = save_boot_choice((uint8_t)initial);
        if (err != ESP_OK) {
            voice_test_boot = false;
            ESP_LOGE(TAG, "Cannot update remembered mode: %s", esp_err_to_name(err));
        }
    }
    const bool valid_saved = read == ESP_OK && (saved == DIRECT_AP || remembered == DIRECT_AI);
    ESP_LOGI(TAG, "Boot mode: %s (%s, reset reason %d)", initial == DIRECT_AI ? "AI" : "config",
             recovery ? "recovery" : valid_saved ? "saved" : "default", (int)reason);
    return initial;
}

/* Caller holds guard. Motion remains locked during transfer; the watchdog
 * waits for an already-started bounded trajectory before rebooting. */
static bool request_mode_locked(direct_mode_t target, uint64_t delay_ms, bool voice_test)
{
    switch (direct_mode_decide(mode, target)) {
    case DIRECT_MODE_SWITCH: {
        const uint8_t next = target == DIRECT_AI && voice_test ? DIRECT_BOOT_AI_VOICE_TEST : (uint8_t)target;
        const esp_err_t err = save_boot_choice(next);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Cannot persist mode request: %s", esp_err_to_name(err));
            return false;
        }
        set_restart(delay_ms);
        return true;
    }
    default: return false;
    }
}

bool direct_app_request_mode(direct_mode_t target)
{
    state_lock();
    const bool accepted = mode == DIRECT_AI && target == DIRECT_AP && request_mode_locked(target, RECOVERY_RESTART_DELAY_MS, false);
    state_unlock();
    return accepted;
}

bool direct_app_start_ai(bool voice_test)
{
    state_lock();
    const bool accepted = mode == DIRECT_AP && request_mode_locked(DIRECT_AI, WEB_RESTART_DELAY_MS, voice_test);
    state_unlock();
    return accepted;
}

bool direct_app_ai_active(void)
{
    state_lock();
    const bool active = (mode == DIRECT_AI);
    state_unlock();
    return active;
}

static bool submit_plan(const uint8_t *plan, uint8_t count, bool authenticated_remote)
{
    if (!plan || !count || count > DIRECT_REMOTE_PLAN_MAX) return false;
    uint16_t first_pulse;
    state_lock();
    const bool mode_ok = authenticated_remote ? mode == DIRECT_AI : direct_mode_can_move(mode);
    bool accept = mode_ok && armed && !busy && !fault && drive.active == DIRECT_DRIVE_STOP &&
                  gpio_get_level(BOOT_GPIO) != 0 &&
                  direct_target(&calibration, plan[0], &first_pulse);
    for (uint8_t i = 1; accept && i < count; ++i) {
        uint16_t ignored;
        accept = direct_target(&calibration, plan[i], &ignored);
    }
    if (accept) {
        memcpy(motion_plan, plan, count);
        motion_plan_count = count;
        motion_plan_index = 0;
        busy = true;
        target_pulse = first_pulse;
    }
    state_unlock();
    if (accept) xTaskNotifyGive(motion_task);
    return accept;
}

bool direct_app_move(uint8_t direction)
{
    const uint8_t plan[] = {direction};
    return submit_plan(plan, 1, false);
}

bool direct_app_remote_move(uint8_t direction)
{
    const uint8_t plan[] = {direction};
    return submit_plan(plan, 1, true);
}

bool direct_app_remote_action(const direct_remote_motion_t *motion)
{
    return motion && submit_plan(motion->plan, motion->count, true);
}

direct_drive_result_t direct_app_remote_drive(direct_drive_t command)
{
    state_lock();
    const uint64_t now = now_ms();
    direct_drive_result_t result = DIRECT_DRIVE_REJECTED;
    if (command != DIRECT_DRIVE_FORWARD && command != DIRECT_DRIVE_BACKWARD) {
        drive_stop_locked(now);
    } else if (!drive.apply || !drive.enabled) {
        drive_stop_locked(now);
        result = DIRECT_DRIVE_DISABLED;
    } else if (drive.active != DIRECT_DRIVE_STOP) {
        /* Never extend a pulse or reverse without a stop and a fresh press. */
        drive_stop_locked(now);
    } else if (now >= drive.restart_after_ms && mode == DIRECT_AI && armed && !busy && !fault &&
               gpio_get_level(BOOT_GPIO) != 0) {
        drive.cutoff_ms = now + DRIVE_PULSE_MS;
        drive.active = command;
        if (drive.apply(command, drive.cutoff_ms)) result = DIRECT_DRIVE_ACCEPTED;
        else {
            fault = true;
            armed = false;
            drive_stop_locked(now);
        }
    }
    state_unlock();
    return result;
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
        bool continue_plan = false;
        state_lock();
        if (err == ESP_OK) {
            current_pulse = to;
            if (motion_plan_index + 1 < motion_plan_count) {
                ++motion_plan_index;
                uint16_t next;
                if (direct_target(&calibration, motion_plan[motion_plan_index], &next)) {
                    target_pulse = next;
                    continue_plan = true;
                } else {
                    fault = true;
                    armed = false;
                }
            } else {
                motion_plan_count = 0;
            }
        } else {
            fault = true;
            armed = false;
            motion_plan_count = 0;
        }
        busy = continue_plan;
        state_unlock();
        if (continue_plan) xTaskNotifyGive(motion_task);
    }
}

typedef enum { LCD_NONE, LCD_AI, LCD_BLE_PIN, LCD_CHROMECAST, LCD_CLOUD_PIN } lcd_page_t;

typedef struct {
    lcd_page_t page;
    char text[DIRECT_VOICE_TEST_LABEL_CAP];
    const char *feedback;
    unsigned seconds;
    direct_ble_search_state_t search;
    direct_ble_remote_link_t remote;
} lcd_view_t;

static void update_ai_screen(lcd_view_t *previous, direct_voice_test_t *test,
                             direct_wake_feedback_t *wake, uint64_t now)
{
    char code[DIRECT_PAIRING_CODE_LEN + 1] = {0};
    unsigned seconds = 0;
    const direct_pairing_view_t pairing = direct_pairing_view(code, &seconds);
    char ble_code[7] = {0};
    unsigned ble_seconds = 0;
    const bool ble_pairing = direct_ble_pairing_view(ble_code, &ble_seconds);
    direct_ble_remote_link_t remote;
    const direct_ble_search_state_t search = direct_ble_chromecast_search_view(&remote);
    const bool followup = direct_voice_followup_pending();
    char hint[DIRECT_VOICE_TEST_LABEL_CAP];
    direct_voice_test_label(test, now, followup, hint);
    if (!hint[0] && followup) snprintf(hint, sizeof(hint), "%s", "SAY COMMAND");
    const char *wake_feedback = direct_wake_feedback_label(wake, now, direct_voice_wake_feedback());
    const char *key_feedback = direct_cc_input_feedback(now);

    lcd_view_t next = {.page = LCD_AI};
    const char *text;
    if (ble_pairing) {
        next.page = LCD_BLE_PIN;
        next.seconds = ble_seconds;
        text = ble_code;
    } else if (!hint[0] && search != DIRECT_BLE_SEARCH_IDLE) {
        next.page = LCD_CHROMECAST;
        next.search = search;
        text = "";
    } else if (!hint[0] && !wake_feedback && pairing == DUCK_PAIR_CODE) {
        next.page = LCD_CLOUD_PIN;
        next.seconds = seconds;
        text = code;
    } else {
        const bool listening = direct_turn_remote_capture_active();
        const bool thinking = direct_turn_wav_pending() || direct_voice_waiting_for_reply();
        next.remote = remote;
        next.feedback = key_feedback ? key_feedback : wake_feedback;
        if (direct_tts_playing_pcm()) text = "Speaking";
        else if (thinking) text = "Thinking";
        else if (listening) text = "Listening";
        else if (hint[0]) text = hint;
        else if (pairing == DUCK_PAIR_CHECKING) text = "PAIR CHECK";
        else if (pairing == DUCK_PAIR_BOUND) text = "PAIRED";
        else if (pairing == DUCK_PAIR_RETRY) text = "PAIR RETRY";
        else if (pairing == DUCK_PAIR_WIFI) text = "PAIR WIFI";
        else switch (direct_agent_state()) {
            case DUCK_AGENT_STARTING: text = "START"; break;
            case DUCK_AGENT_NEED_CONFIG: text = "NEED CONFIG"; break;
            case DUCK_AGENT_CONNECTING: text = "CONNECTING"; break;
            case DUCK_AGENT_READY: text = "SAY WAKE"; break;
            case DUCK_AGENT_TURN_ERROR: text = "Please retry"; break;
            case DUCK_AGENT_ERROR:
            default: text = "AI INIT ERROR"; break;
        }
    }
    snprintf(next.text, sizeof(next.text), "%s", text);
    if (next.page == previous->page && next.feedback == previous->feedback &&
        next.seconds == previous->seconds && next.search == previous->search && next.remote == previous->remote &&
        !strcmp(next.text, previous->text)) return;
    *previous = next;
    esp_err_t err;
    switch (next.page) {
        case LCD_BLE_PIN: err = direct_display_ble_pairing(next.text, next.seconds); break;
        case LCD_CHROMECAST: err = direct_display_chromecast(next.search); break;
        case LCD_CLOUD_PIN: err = direct_display_pairing(next.text, next.seconds); break;
        default: err = direct_display_ai_feedback(next.text, next.feedback, next.remote); break;
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "AI status screen unavailable: %s", esp_err_to_name(err));
}

static void handle_button_release(uint64_t held_ms)
{
    state_lock();
    if (mode == DIRECT_AI && held_ms >= RECOVERY_HOLD_MS) {
        (void)request_mode_locked(DIRECT_AP, RECOVERY_RESTART_DELAY_MS, false); /* Works even when speech or Wi-Fi is unavailable. */
    } else if (mode == DIRECT_AI && held_ms >= BLE_PAIR_HOLD_MS) {
        state_unlock();
        if (direct_ble_open_pairing()) ESP_LOGI(TAG, "AI BLE enrollment window opened");
        else ESP_LOGW(TAG, "AI BLE enrollment unavailable");
        return;
    } else if (held_ms >= DEBOUNCE_MS && held_ms < RECOVERY_HOLD_MS && !busy && !fault &&
               direct_calibration_valid(&calibration)) {
        if (direct_mode_can_move(mode) || mode == DIRECT_AI) {
            armed = true;
            ESP_LOGI(TAG, "Neck controls armed");
        }
    }
    state_unlock();
}

static void button_and_watchdog(void *arg)
{
    (void)arg;
    bool first_release = false, pressed = false;
    uint64_t since = 0;
    lcd_view_t previous = {0};
    direct_wake_feedback_t feedback_view = {0};
    direct_voice_test_t test = {
        .phase = voice_test_boot ? DIRECT_VOICE_TEST_QUIET : DIRECT_VOICE_TEST_OFF,
        .until_ms = now_ms() + DIRECT_VOICE_TEST_QUIET_MS,
    };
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
        drive_watchdog_locked(now, down);
        const bool restart = mode == DIRECT_RESTARTING && !down && !busy &&
                             drive.active == DIRECT_DRIVE_STOP && now >= restart_at;
        const direct_mode_t display_mode = mode;
        state_unlock();
        if (restart) esp_restart();
        if (display_mode == DIRECT_AI) update_ai_screen(&previous, &test, &feedback_view, now);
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
    snprintf(ap_ssid, sizeof(ap_ssid), "FlashDuck-%02X%02X%02X", mac[3], mac[4], mac[5]);
    err = esp_netif_init();
    if (err == ESP_OK) err = esp_event_loop_create_default();
    if (err == ESP_OK) err = direct_web_start(ap_ssid, DIRECT_HOTSPOT_PASSWORD);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "AP SSID: %s; open http://" DIRECT_HOTSPOT_HOST "/", ap_ssid);
        /* The LCD is informational: losing it must not restart the network or arm motion. */
        const esp_err_t display = direct_display_ap(ap_ssid, DIRECT_HOTSPOT_PASSWORD);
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
    const direct_mode_t initial = load_boot_mode(esp_reset_reason());
    mode = initial;
    if (voice_test_boot) ESP_LOGI(TAG, "Voice LCD test: quiet 20s, then observe 8s after wake acknowledgement");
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
    /* The recognizer has its own worker. Network/agent startup must never gate
     * the return command, including when credentials are missing. */
    if (initial == DIRECT_AI) {
        err = direct_ble_start();
        if (err != ESP_OK) ESP_LOGW(TAG, "BLE remote unavailable: %s", esp_err_to_name(err));
        err = direct_voice_start();
        if (err != ESP_OK) ESP_LOGW(TAG, "Voice unavailable; hold BOOT to exit: %s", esp_err_to_name(err));
        err = direct_agent_start();
    } else {
        err = start_ap();
        ESP_LOGI(TAG, "Configuration mode: microphone listening disabled");
        if (err == ESP_OK && start_config_usb() && xTaskCreate(config_usb_worker, "duck_config_usb", 3072, NULL, 3, NULL) == pdPASS)
            puts("duck.config: type ai to use the selected Wi-Fi profile");
        else if (err == ESP_OK)
            ESP_LOGW(TAG, "Configuration USB command unavailable");
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "Mode startup failed: %s", esp_err_to_name(err));
}
