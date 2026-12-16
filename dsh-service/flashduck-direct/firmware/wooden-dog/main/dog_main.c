#include "dog_motor.h"
#include "direct_app.h"
#include "direct_ble.h"
#ifdef WOODEN_DOG_WAKE
#include "dog_wake.h"
#endif

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#define BOOT_PIN GPIO_NUM_0
static const char *const TAG = "wooden_dog";

/* Shared BLE gates the host on the selected operating mode. This project has
 * only a local HID-central mode; no Duck AI, networking or peripheral service. */
bool direct_app_ai_active(void)
{
    return true;
}

void app_main(void)
{
    esp_err_t err = dog_motor_init();
    if (err == ESP_OK) {
        const gpio_config_t boot = {
            .pin_bit_mask = UINT64_C(1) << BOOT_PIN,
            .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        err = gpio_config(&boot);
    }
    /* Never erase NVS to recover from incompatible or exhausted contents. */
    if (err == ESP_OK) err = nvs_flash_init();
    if (err == ESP_OK) err = direct_ble_start();
    if (err != ESP_OK) {
        dog_motor_link_lost();
        ESP_LOGE(TAG, "Board initialization failed, motor disarmed: %s", esp_err_to_name(err));
        return;
    }
#ifdef WOODEN_DOG_WAKE
    if (dog_wake_start() != ESP_OK) ESP_LOGW(TAG, "Offline wake unavailable");
    ESP_LOGI(TAG, "wooden-dog-luxiaoban-cam: GPIO47/21 stopped; BLE HID + local wake probe");
#else
    ESP_LOGI(TAG, "wooden-dog-luxiaoban-cam: GPIO47/21 stopped; BLE HID only");
#endif

    /* Require a debounced release before accepting any press. In particular,
     * holding BOOT through startup can never trigger pairing or motion. */
    bool raw = true, stable = true;
    int64_t changed = esp_timer_get_time(), pressed = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10));
        const int64_t now = esp_timer_get_time();
        const bool read_down = gpio_get_level(BOOT_PIN) == 0;
        if (read_down != raw) {
            raw = read_down;
            changed = now;
        }
        if (stable == raw || now - changed < 40000) continue;
        stable = raw;
        if (stable) {
            dog_motor_local_stop();
            pressed = now;
        } else if (pressed) {
            const int64_t held = now - pressed;
            pressed = 0;
            if (held >= 2000000 && held < 5000000) {
                err = direct_ble_connect_chromecast();
                ESP_LOGI(TAG, "Local Chromecast scan: %s", esp_err_to_name(err));
            } else if (held >= 5000000 && held < 9000000) {
                if (dog_motor_local_arm()) ESP_LOGI(TAG, "Armed for 15s; waiting for HID neutral");
                else ESP_LOGW(TAG, "Motor not armed: HID input or motor unavailable");
            }
        }
    }
}
