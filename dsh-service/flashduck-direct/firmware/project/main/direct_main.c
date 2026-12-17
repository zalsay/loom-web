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
#define LEFT_LEG_GPIO GPIO_NUM_5
#define RIGHT_LEG_GPIO GPIO_NUM_43
#define LEFT_FOOT_GPIO GPIO_NUM_6
#define RIGHT_FOOT_GPIO GPIO_NUM_44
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
static direct_leg_calibration_t leg_calibration;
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

/* Leg/foot servos are on the pin positions fixed by the CAM board config.
 * No PWM or drive output is enabled until per-robot leg calibration is
 * loaded and the existing neck calibration has been armed by BOOT. The
 * gait worker samples at 30 ms, applies the official 700 deg/s limiter and
 * homes every accepted command through the same bounded ramp. The cutoff
 * covers the planned gait and homing; if the worker is still active at that
 * deadline, the independent watchdog requests a stop and the worker still
 * homes before admitting another command. */
typedef enum { DRIVE_OWNER_NONE, DRIVE_OWNER_REMOTE_ACTION, DRIVE_OWNER_CHROMECAST } drive_owner_t;

static struct drive_control {
    bool enabled;
    direct_drive_t active;
    drive_owner_t owner;
    uint64_t cutoff_ms, restart_after_ms;
    direct_gait_plan_t plan;
    bool stop_requested;
} drive;

enum { DRIVE_REST_MS = 250 };

static void drive_stop_locked(uint64_t now)
{
    (void)now;
    if (drive.active == DIRECT_DRIVE_STOP) return;
    drive.stop_requested = true;
}

static void drive_watchdog_locked(uint64_t now, bool boot_down)
{
    if (boot_down || !drive.enabled || !armed || fault || mode != DIRECT_AI || now >= drive.cutoff_ms)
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

static bool submit_gait(const direct_gait_plan_t *plan, direct_drive_t command, drive_owner_t owner)
{
    if (!plan || command == DIRECT_DRIVE_STOP) return false;
    state_lock();
    const uint64_t now = now_ms();
    const bool accept = mode == DIRECT_AI && drive.enabled && armed && !busy && !fault &&
                        drive.active == DIRECT_DRIVE_STOP && now >= drive.restart_after_ms &&
                        gpio_get_level(BOOT_GPIO) != 0 &&
                        direct_calibration_valid(&calibration) &&
                        direct_leg_calibration_valid(&leg_calibration);
    if (accept) {
        drive.plan = *plan;
        drive.active = command;
        drive.owner = owner;
        drive.stop_requested = false;
        drive.cutoff_ms = now + direct_gait_total_ms(plan);
        busy = true;
    }
    state_unlock();
    if (accept) xTaskNotifyGive(motion_task);
    return accept;
}

static direct_drive_t gait_drive_command(const direct_gait_plan_t *plan)
{
    if (plan->kind == DIRECT_GAIT_TURN)
        return plan->direction < 0 ? DIRECT_DRIVE_RIGHT : DIRECT_DRIVE_LEFT;
    return plan->direction < 0 ? DIRECT_DRIVE_BACKWARD : DIRECT_DRIVE_FORWARD;
}

bool direct_app_remote_action(const direct_remote_control_t *control)
{
    if (!control) return false;
    if (control->kind == DIRECT_REMOTE_CONTROL_STOP) {
        (void)direct_app_remote_stop();
        return true;
    }
    if (control->kind == DIRECT_REMOTE_CONTROL_GAIT) {
        direct_gait_plan_t plan;
        if (!direct_gait_plan_init(&plan, control->gait.kind, control->gait.direction,
                                   control->gait.steps)) return false;
        return submit_gait(&plan, gait_drive_command(&plan), DRIVE_OWNER_REMOTE_ACTION);
    }
    if (control->kind != DIRECT_REMOTE_CONTROL_NECK) return false;
    return submit_plan(control->plan, control->count, true);
}

static bool stop_if_owner(drive_owner_t owner)
{
    state_lock();
    const bool active = drive.active != DIRECT_DRIVE_STOP && drive.owner == owner;
    if (active) drive_stop_locked(now_ms());
    state_unlock();
    if (active) xTaskNotifyGive(motion_task);
    return active;
}

bool direct_app_remote_stop(void)
{
    state_lock();
    const bool active = drive.active != DIRECT_DRIVE_STOP;
    if (active) drive_stop_locked(now_ms());
    state_unlock();
    if (active) xTaskNotifyGive(motion_task);
    return active;
}

void direct_app_remote_control_lost(void)
{
    (void)stop_if_owner(DRIVE_OWNER_REMOTE_ACTION);
}

void direct_app_remote_chromecast_stop(void)
{
    (void)stop_if_owner(DRIVE_OWNER_CHROMECAST);
}

direct_drive_result_t direct_app_remote_drive(direct_drive_t command)
{
    if (command == DIRECT_DRIVE_STOP) {
        (void)direct_app_remote_stop();
        return DIRECT_DRIVE_REJECTED;
    }
    direct_remote_gait_t gait = {0};
    switch (command) {
        case DIRECT_DRIVE_FORWARD: gait.kind = DIRECT_GAIT_WALK; gait.direction = 1; break;
        case DIRECT_DRIVE_BACKWARD: gait.kind = DIRECT_GAIT_WALK; gait.direction = -1; break;
        case DIRECT_DRIVE_LEFT: gait.kind = DIRECT_GAIT_TURN; gait.direction = 1; break;
        case DIRECT_DRIVE_RIGHT: gait.kind = DIRECT_GAIT_TURN; gait.direction = -1; break;
        default: return DIRECT_DRIVE_REJECTED;
    }
    gait.steps = 1;
    direct_gait_plan_t plan;
    if (!direct_gait_plan_init(&plan, gait.kind, gait.direction, gait.steps))
        return DIRECT_DRIVE_REJECTED;
    state_lock();
    const bool enabled = drive.enabled && direct_leg_calibration_valid(&leg_calibration);
    state_unlock();
    if (!enabled) return DIRECT_DRIVE_DISABLED;
    return submit_gait(&plan, command, DRIVE_OWNER_CHROMECAST) ? DIRECT_DRIVE_ACCEPTED : DIRECT_DRIVE_REJECTED;
}

static uint32_t pulse_duty(uint16_t pulse)
{
    return ((uint32_t)pulse * (UINT32_C(1) << PWM_RESOLUTION) + PWM_PERIOD_US / 2) / PWM_PERIOD_US;
}

enum {
    PWM_CHANNEL_COUNT = 5,
    PWM_NECK = 0,
    PWM_LEFT_LEG,
    PWM_RIGHT_LEG,
    PWM_LEFT_FOOT,
    PWM_RIGHT_FOOT,
};

/* Gait joint order is the official left leg, right leg, left foot, right foot.
 * Neck keeps LEDC timer 0 / channel 0 for compatibility with the existing neck
 * path; leg channels use the same 50 Hz timer. */
static const gpio_num_t pwm_gpio[PWM_CHANNEL_COUNT] = {
    NECK_GPIO, LEFT_LEG_GPIO, RIGHT_LEG_GPIO, LEFT_FOOT_GPIO, RIGHT_FOOT_GPIO,
};
static const ledc_channel_t pwm_channel[PWM_CHANNEL_COUNT] = {
    LEDC_CHANNEL_0, LEDC_CHANNEL_1, LEDC_CHANNEL_2, LEDC_CHANNEL_3, LEDC_CHANNEL_4,
};
static bool pwm_timer_ready;
static uint8_t pwm_attached;
static int pwm_angle[PWM_CHANNEL_COUNT];
static uint64_t pwm_last_ms[PWM_CHANNEL_COUNT];

static esp_err_t pwm_start_channels(uint8_t mask, const uint16_t pulses[PWM_CHANNEL_COUNT])
{
    if (!pwm_timer_ready) {
        const ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = PWM_RESOLUTION,
            .timer_num = LEDC_TIMER_0,
            .freq_hz = 50,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        const esp_err_t err = ledc_timer_config(&timer);
        if (err != ESP_OK) return err;
        pwm_timer_ready = true;
    }
    for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) {
        if (!(mask & (1u << i)) || (pwm_attached & (1u << i))) continue;
        const ledc_channel_config_t channel = {
            .gpio_num = pwm_gpio[i],
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = pwm_channel[i],
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = LEDC_TIMER_0,
            .duty = pulse_duty(pulses[i]),
            .hpoint = 0,
        };
        const esp_err_t err = ledc_channel_config(&channel);
        if (err != ESP_OK) return err;
        pwm_attached |= (uint8_t)(1u << i);
    }
    return ESP_OK;
}

static esp_err_t pwm_write_pulse(unsigned index, uint16_t pulse)
{
    return ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, pwm_channel[index],
                                    pulse_duty(pulse), 0);
}

static void pwm_fail_stop(void)
{
    for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i)
        if (pwm_attached & (1u << i))
            (void)ledc_stop(LEDC_LOW_SPEED_MODE, pwm_channel[i], 0);
    pwm_attached = 0;
}

static uint16_t neck_pulse_for_angle(int angle)
{
    return direct_gait_neck_pulse(calibration.center_us, calibration.left_us,
                                  calibration.right_us, angle);
}

static esp_err_t write_gait_angle(unsigned index, int target, uint64_t now)
{
    const uint32_t elapsed = now > pwm_last_ms[index] ?
                             (uint32_t)(now - pwm_last_ms[index]) : 0;
    const int limited = direct_gait_limit_angle(pwm_angle[index], target, elapsed,
                                                DIRECT_GAIT_LIMIT_DEG_S);
    const uint16_t pulse = index == PWM_NECK ? neck_pulse_for_angle(limited) :
                           direct_gait_joint_pulse(&leg_calibration.joint[index - 1], limited);
    const esp_err_t err = pwm_write_pulse(index, pulse);
    if (err == ESP_OK) {
        pwm_angle[index] = limited;
        pwm_last_ms[index] = now;
    }
    return err;
}

/* The watchdog and this check share the guard. The worker never relies on the
 * display task; cutoff is also enforced here before each sample wait. */
static bool gait_abort_requested(void)
{
    state_lock();
    const bool abort = drive.active == DIRECT_DRIVE_STOP || drive.stop_requested ||
                       mode != DIRECT_AI || !armed || fault || now_ms() >= drive.cutoff_ms;
    state_unlock();
    return abort;
}

static bool gait_wait_until(uint64_t deadline)
{
    for (;;) {
        if (gait_abort_requested()) return false;
        const uint64_t now = now_ms();
        if (now >= deadline) return true;
        uint64_t wait = deadline - now;
        if (wait > 10u) wait = 10u;
        if (!wait) wait = 1u;
        vTaskDelay(pdMS_TO_TICKS((uint32_t)wait));
    }
}

typedef enum { GAIT_RUN_DONE, GAIT_RUN_ABORTED, GAIT_RUN_FAILED } gait_run_result_t;

static gait_run_result_t gait_run_plan(const direct_gait_plan_t *plan, uint64_t start_ms)
{
    const unsigned samples = direct_gait_cycle_samples(plan);
    if (!samples) return GAIT_RUN_FAILED;
    unsigned sample = 0;
    for (unsigned cycle = 0; cycle < plan->steps; ++cycle) {
        const uint64_t cycle_start = start_ms +
            (uint64_t)cycle * ((uint64_t)plan->period_ms + DIRECT_GAIT_CYCLE_PAUSE_MS);
        for (unsigned i = 0; i < samples; ++i, ++sample) {
            const uint64_t deadline = cycle_start + (uint64_t)(i + 1) * DIRECT_GAIT_SAMPLE_MS;
            if (!gait_wait_until(deadline)) return GAIT_RUN_ABORTED;
            const uint64_t now = now_ms();
            for (unsigned joint = 0; joint < DIRECT_GAIT_JOINT_COUNT; ++joint) {
                const int angle = direct_gait_joint_angle(plan, joint, sample);
                const esp_err_t err = write_gait_angle(PWM_LEFT_LEG + joint, angle, now);
                if (err != ESP_OK) return GAIT_RUN_FAILED;
            }
            const int neck = 135 + direct_gait_head_delta(plan, sample);
            const esp_err_t err = write_gait_angle(PWM_NECK, neck, now);
            if (err != ESP_OK) return GAIT_RUN_FAILED;
        }
        if (!gait_wait_until(cycle_start + plan->period_ms + DIRECT_GAIT_CYCLE_PAUSE_MS))
            return GAIT_RUN_ABORTED;
    }
    /* Execute's final zero-length cycle and post delay. */
    return gait_wait_until(start_ms +
                           (uint64_t)plan->steps *
                           ((uint64_t)plan->period_ms + DIRECT_GAIT_CYCLE_PAUSE_MS) +
                           DIRECT_GAIT_POST_DELAY_MS) ? GAIT_RUN_DONE : GAIT_RUN_ABORTED;
}

/* Cosine easing from the last commanded pose to the official rest pose. The
 * home ramp is intentionally not interruptible: it is the stop path itself
 * and remains bounded by the limiter and constants. */
static esp_err_t gait_home(void)
{
    int start_angle[PWM_CHANNEL_COUNT];
    for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) start_angle[i] = pwm_angle[i];
    const uint64_t start = now_ms();
    const uint64_t finish = start + DIRECT_GAIT_HOME_MS;
    for (;;) {
        const uint64_t now = now_ms();
        uint64_t elapsed = now > start ? now - start : 0;
        const bool complete = elapsed >= DIRECT_GAIT_HOME_MS;
        if (elapsed > DIRECT_GAIT_HOME_MS) elapsed = DIRECT_GAIT_HOME_MS;
        for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) {
            const int rest = i == PWM_NECK ? 135 : 90;
            const int target = direct_gait_ease_angle(start_angle[i], rest, (unsigned)elapsed,
                                                      DIRECT_GAIT_HOME_MS);
            const esp_err_t err = write_gait_angle(i, target, now);
            if (err != ESP_OK) return err;
        }
        if (complete) break;
        uint64_t wait = finish > now ? finish - now : 1u;
        if (wait > 10u) wait = 10u;
        vTaskDelay(pdMS_TO_TICKS((uint32_t)wait));
    }
    /* MoveServos' final adjustment; the rate limiter keeps it bounded. */
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        bool at_rest = true;
        for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) {
            const int rest = i == PWM_NECK ? 135 : 90;
            if (pwm_angle[i] != rest) { at_rest = false; break; }
        }
        if (at_rest) break;
        const uint64_t now = now_ms();
        for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) {
            const int rest = i == PWM_NECK ? 135 : 90;
            const esp_err_t err = write_gait_angle(i, rest, now);
            if (err != ESP_OK) return err;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i)
        if (pwm_angle[i] != (i == PWM_NECK ? 135 : 90)) return ESP_ERR_INVALID_STATE;
    /* Official Home settles 200 ms after MoveServos returns. */
    vTaskDelay(pdMS_TO_TICKS(DIRECT_GAIT_SETTLE_MS));
    return ESP_OK;
}

static void finish_drive(bool ok, bool homed)
{
    if (!ok) {
        pwm_fail_stop();
        ESP_LOGE(TAG, "Gait PWM fault; motion locked until reboot");
    }
    state_lock();
    if (!ok) {
        fault = true;
        armed = false;
    }
    drive.active = DIRECT_DRIVE_STOP;
    drive.owner = DRIVE_OWNER_NONE;
    drive.stop_requested = false;
    drive.restart_after_ms = now_ms() + DRIVE_REST_MS;
    if (homed && direct_calibration_valid(&calibration)) current_pulse = calibration.center_us;
    busy = false;
    state_unlock();
}

static void run_drive(void)
{
    direct_gait_plan_t plan;
    uint16_t neck_pulse;
    state_lock();
    plan = drive.plan;
    neck_pulse = current_pulse;
    state_unlock();

    const bool neck_ok = direct_calibration_valid(&calibration);
    const bool legs_ok = direct_leg_calibration_valid(&leg_calibration);
    if (!neck_ok || !legs_ok) { finish_drive(false, false); return; }
    /* A link loss, mode change or cutoff can arrive between admission and
     * this task being scheduled. Do not attach PWM after the request; an
     * already-attached leg channel might still hold an old gait pose. */
    if (gait_abort_requested()) {
        if (pwm_attached) finish_drive(gait_home() == ESP_OK, false);
        else finish_drive(true, false);
        return;
    }

    const uint64_t start = now_ms();
    uint16_t initial[PWM_CHANNEL_COUNT] = {0};
    initial[PWM_NECK] = neck_pulse;
    for (unsigned joint = 0; joint < DIRECT_GAIT_JOINT_COUNT; ++joint) {
        pwm_angle[PWM_LEFT_LEG + joint] = 90;
        initial[PWM_LEFT_LEG + joint] =
            direct_gait_joint_pulse(&leg_calibration.joint[joint], 90);
    }
    pwm_angle[PWM_NECK] = direct_gait_neck_angle_from_pulse(
        calibration.center_us, calibration.left_us, calibration.right_us, neck_pulse);
    for (unsigned i = 0; i < PWM_CHANNEL_COUNT; ++i) pwm_last_ms[i] = start;
    if (pwm_start_channels((uint8_t)((1u << PWM_CHANNEL_COUNT) - 1u), initial) != ESP_OK) {
        finish_drive(false, false);
        return;
    }

    const gait_run_result_t result = gait_run_plan(&plan, start);
    if (result == GAIT_RUN_FAILED) { finish_drive(false, false); return; }
    /* Both a completed gait and a stop path return to rest. If the gait was
     * aborted, skip the post delay and home immediately. An attached gait
     * channel can be at a nonzero angle even when this command never wrote
     * a sample. */
    const esp_err_t home = gait_home();
    finish_drive(home == ESP_OK, false);
}

static void motion_worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        state_lock();
        const bool gait = drive.active != DIRECT_DRIVE_STOP;
        const bool neck = !gait && motion_plan_count != 0;
        const uint16_t from = current_pulse, to = target_pulse;
        state_unlock();
        if (gait) {
            run_drive();
            continue;
        }
        if (!neck) continue;
        esp_err_t err = ESP_OK;
        if (!(pwm_attached & (1u << PWM_NECK))) {
            uint16_t initial[PWM_CHANNEL_COUNT] = {0};
            initial[PWM_NECK] = from;
            err = pwm_start_channels(1u << PWM_NECK, initial);
        }
        for (unsigned step = 1; err == ESP_OK && from != to && step <= DIRECT_MOVE_STEPS; ++step) {
            /* One extra tick prevents a shortened first period at a tick boundary. */
            vTaskDelay(pdMS_TO_TICKS(DIRECT_STEP_MS) + 1);
            const uint16_t pulse = direct_interpolate(from, to, step);
            err = pwm_write_pulse(PWM_NECK, pulse);
        }
        if (err != ESP_OK) {
            pwm_fail_stop();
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
            ESP_LOGI(TAG, drive.enabled ? "Motion controls armed (neck and gait)" :
                     "Neck controls armed (leg calibration missing; gait disabled)");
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

static bool read_leg_joint(nvs_handle_t h, const char *prefix,
                           direct_servo_calibration_t *out)
{
    char key[16];
    direct_servo_calibration_t next = {0};
    snprintf(key, sizeof(key), "%s_center_us", prefix);
    if (nvs_get_u16(h, key, &next.center_us) != ESP_OK) return false;
    snprintf(key, sizeof(key), "%s_zero_us", prefix);
    if (nvs_get_u16(h, key, &next.zero_us) != ESP_OK) return false;
    snprintf(key, sizeof(key), "%s_full_us", prefix);
    if (nvs_get_u16(h, key, &next.full_us) != ESP_OK) return false;
    if (!direct_servo_calibration_valid(&next)) return false;
    *out = next;
    return true;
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
    static const char *const leg_keys[DIRECT_GAIT_JOINT_COUNT] = {
        "ll", "rl", "lf", "rf",
    };
    direct_leg_calibration_t legs = {0};
    bool legs_ok = true;
    for (unsigned i = 0; i < DIRECT_GAIT_JOINT_COUNT; ++i)
        legs_ok = read_leg_joint(h, leg_keys[i], &legs.joint[i]) && legs_ok;
    if (legs_ok && direct_leg_calibration_valid(&legs) &&
        direct_calibration_valid(&calibration)) {
        leg_calibration = legs;
        drive.enabled = true;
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
    if (!drive.enabled) ESP_LOGW(TAG, "Missing or invalid leg calibration; gait disabled");
    else ESP_LOGI(TAG, "Leg calibration loaded; gait enabled after BOOT arming");
    const gpio_config_t input = {
        .pin_bit_mask = UINT64_C(1) << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    guard = xSemaphoreCreateMutex();
    if (!guard || gpio_config(&input) != ESP_OK ||
        xTaskCreate(motion_worker, "duck_motion", 4096, NULL, 5, &motion_task) != pdPASS ||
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
