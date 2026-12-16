#include "dog_motor.h"
#include "dog_policy.h"

#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "soc/gpio_sig_map.h"

#define DOG_INA GPIO_NUM_47
#define DOG_INB GPIO_NUM_21
static const char *const TAG = "dog_motor";
static SemaphoreHandle_t lock;
static rmt_channel_handle_t tx;
static rmt_encoder_handle_t encoder;
static dog_policy_t policy;
static bool ready, started, linked;

/* One finite pulse, preloaded wholly in peripheral memory. With no software
 * work after TX starts, the RMT emits the trailing low and then idles low. */
#define TX_SYMBOLS 48
#define HIGH_COUNT 16
#define HALF_US (DOG_PULSE_US / (2 * HIGH_COUNT))
_Static_assert(DOG_PULSE_US <= 1000000 && HALF_US > 0 && HALF_US <= 32767 &&
               HALF_US * 2 * HIGH_COUNT == DOG_PULSE_US, "Invalid motor duration");
_Static_assert(HIGH_COUNT + 2 < TX_SYMBOLS / 2, "Keep high, low and EOF before refill");
static const rmt_symbol_word_t pulse[] = {
    [0 ... HIGH_COUNT - 1] = {.duration0 = HALF_US, .level0 = 1, .duration1 = HALF_US, .level1 = 1},
    {.duration0 = 1, .level0 = 0, .duration1 = 1, .level1 = 0},
};

static void fail_locked(esp_err_t err)
{
    /* The output latch has always been low. Detach the matrix signal before
     * reporting an error, and never re-enable the motor until reboot. */
    esp_rom_gpio_connect_out_signal(DOG_INA, SIG_GPIO_OUT_IDX, false, false);
    (void)dog_disarm(&policy);
    ready = false;
    ESP_LOGE(TAG, "Motor fault; output disabled until reboot (%s)", esp_err_to_name(err));
}

static void stop_locked(void)
{
    if (!ready || !started) return;
    started = false;
    esp_err_t err = rmt_disable(tx);
    if (err == ESP_OK) err = rmt_enable(tx);
    if (err != ESP_OK) fail_locked(err);
}

esp_err_t dog_motor_init(void)
{
    const gpio_config_t pins = {
        .pin_bit_mask = (UINT64_C(1) << DOG_INA) | (UINT64_C(1) << DOG_INB),
        .mode = GPIO_MODE_OUTPUT, .pull_down_en = GPIO_PULLDOWN_ENABLE,
    };
    esp_err_t err = gpio_set_level(DOG_INA, 0);
    if (err == ESP_OK) err = gpio_set_level(DOG_INB, 0);
    if (err == ESP_OK) err = gpio_config(&pins);
    if (err != ESP_OK) return err;
    lock = xSemaphoreCreateMutex();
    if (!lock) return ESP_ERR_NO_MEM;

    const rmt_tx_channel_config_t channel = {
        .clk_src = RMT_CLK_SRC_DEFAULT, .gpio_num = DOG_INA,
        .resolution_hz = 1000000, .mem_block_symbols = TX_SYMBOLS, .trans_queue_depth = 1,
        .flags.init_level = 0,
    };
    const rmt_copy_encoder_config_t copy = {};
    err = rmt_new_tx_channel(&channel, &tx);
    if (err == ESP_OK) err = rmt_new_copy_encoder(&copy, &encoder);
    if (err == ESP_OK) err = rmt_enable(tx);
    if (err != ESP_OK) {
        fail_locked(err);
        return err;
    }
    ready = true;
    return ESP_OK;
}

bool dog_motor_local_arm(void)
{
    if (!lock || xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) return false;
    stop_locked();
    const bool armed = ready && linked;
    if (armed) dog_arm(&policy, esp_timer_get_time());
    xSemaphoreGive(lock);
    return armed;
}

void dog_motor_local_stop(void)
{
    if (!lock || xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) return;
    (void)dog_disarm(&policy);
    stop_locked();
    xSemaphoreGive(lock);
}

void dog_motor_link_ready(void)
{
    if (!lock || xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) return;
    linked = true;
    xSemaphoreGive(lock);
}

void dog_motor_link_lost(void)
{
    if (!lock || xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) return;
    linked = false;
    (void)dog_disarm(&policy);
    stop_locked();
    xSemaphoreGive(lock);
}

void dog_motor_hid_report(const uint8_t *value, size_t size)
{
    if (!lock || xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) return;
    if (ready && linked) {
        switch (dog_report(&policy, value, size, esp_timer_get_time())) {
        case DOG_STOP:
            stop_locked();
            break;
        case DOG_PULSE: {
            const rmt_transmit_config_t cfg = {.loop_count = 0, .flags = {.eot_level = 0, .queue_nonblocking = 1}};
            const esp_err_t err = rmt_transmit(tx, encoder, pulse, sizeof(pulse), &cfg);
            if (err == ESP_OK) started = true;
            else fail_locked(err);
            break;
        }
        case DOG_NO_CHANGE:
            break;
        }
    }
    xSemaphoreGive(lock);
}
