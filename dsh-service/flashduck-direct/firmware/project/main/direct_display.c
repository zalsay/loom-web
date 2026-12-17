/* FlashDuck CAM board ONLY. Hardware reference, fixed vendor revision:
 * https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/duckclaw/main/board/board_config.h#L24-L35
 * https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/duckclaw/main/lcd/lcd_display.c#L1629-L1667
 * The NON_CAMERA pinout in the Voice config is NOT compatible: on that board
 * GPIO38 is the right foot. Never probe alternate pins. No LEDC/LVGL, Wi-Fi,
 * motor API, logging or external fonts. */
#include "direct_display.h"
#include "direct_hotspot.h"
#include "direct_pairing_wire.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SIDE 240
#define BAND 6
#define ACCESS_RADIUS 116 /* 4px optically clear border on the circular LCD */
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
_Static_assert(SIDE % BAND == 0, "integral DMA strips");

typedef struct { char symbol; uint8_t row[7]; } glyph_t;
/* Local 5x7 bitmap alphabet. Rows run top to bottom; bit 4 is leftmost.
 * Case is intentional (SSID and URL are rendered literally). */
static const glyph_t font[] = {
    {' ',{0,0,0,0,0,0,0}}, {'-',{0,0,0,31,0,0,0}},
    {'.',{0,0,0,0,0,6,6}}, {':',{0,6,6,0,6,6,0}}, {'/',{1,1,2,4,8,16,16}},
    {'+',{0,4,4,31,4,4,0}},
    {'0',{14,17,19,21,25,17,14}}, {'1',{4,12,4,4,4,4,14}},
    {'2',{14,17,1,2,4,8,31}}, {'3',{30,1,1,14,1,1,30}},
    {'4',{2,6,10,18,31,2,2}}, {'5',{31,16,16,30,1,1,30}},
    {'6',{6,8,16,30,17,17,14}}, {'7',{31,1,2,4,8,8,8}},
    {'8',{14,17,17,14,17,17,14}}, {'9',{14,17,17,15,1,2,12}},
    {'A',{14,17,17,31,17,17,17}}, {'B',{30,17,17,30,17,17,30}},
    {'C',{14,17,16,16,16,17,14}}, {'D',{28,18,17,17,17,18,28}},
    {'E',{31,16,16,30,16,16,31}}, {'F',{31,16,16,30,16,16,16}},
    {'H',{17,17,17,31,17,17,17}}, {'I',{14,4,4,4,4,4,14}},
    {'K',{17,18,20,24,20,18,17}}, {'U',{17,17,17,17,17,17,14}},
    {'L',{16,16,16,16,16,16,31}}, {'M',{17,27,21,21,17,17,17}},
    {'O',{14,17,17,17,17,17,14}}, {'P',{30,17,17,30,16,16,16}},
    {'R',{30,17,17,30,20,18,17}}, {'S',{15,16,16,14,1,1,30}},
    {'T',{31,4,4,4,4,4,4}}, {'V',{17,17,17,17,17,10,4}}, {'Y',{17,17,10,4,4,4,4}},
    {'G',{14,17,16,23,17,17,14}}, {'N',{17,25,25,21,19,19,17}}, {'W',{17,17,17,21,21,27,17}},
    {'J',{7,2,2,2,2,18,12}}, {'Q',{14,17,17,17,21,18,13}},
    {'X',{17,17,10,4,10,17,17}}, {'Z',{31,1,2,4,8,16,31}},
    {'a',{0,0,14,1,15,17,15}}, {'c',{0,0,14,17,16,17,14}},
    {'h',{16,16,22,25,17,17,17}}, {'k',{16,16,18,20,24,20,18}},
    {'l',{12,4,4,4,4,4,14}}, {'p',{0,0,30,17,30,16,16}},
    {'s',{0,0,15,16,14,1,30}}, {'t',{8,8,30,8,8,9,6}}, {'u',{0,0,17,17,17,19,13}},
    {'e',{0,0,14,17,31,16,14}}, {'g',{0,0,15,17,15,1,14}}, {'i',{4,0,12,4,4,4,14}},
    {'n',{0,0,30,17,17,17,17}}, {'r',{0,0,22,25,16,16,16}}, {'y',{0,0,17,17,15,1,14}},
};

static const uint8_t *glyph(char ch)
{
    for (unsigned i = 0; i < COUNT(font); ++i) if (font[i].symbol == ch) return font[i].row;
    return NULL;
}

typedef struct { const char *text; unsigned y, scale; uint16_t color; } line_t;
enum { WHITE = 0xffff, AQUA = 0x6f5e };

/* Tokens are short. Refuse unknown glyphs and any clipping of their bounding
 * boxes on the ROUND glass, not just overflow in the square controller RAM. */
static bool layout_ok(const line_t *lines, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        const line_t *l = &lines[i];
        if (!l->text || !l->scale || l->scale > 5 || !l->text[0]) return false;
        size_t n = 0;
        while (l->text[n]) {
            if (++n > 32 || !glyph(l->text[n-1])) return false;
        }
        int w = (int)((6*n-1)*l->scale);
        int dy0 = (int)l->y - SIDE/2, dy1 = dy0 + (int)l->scale*7 - 1;
        int dx = (w+1)/2;
        if (dx*dx + dy0*dy0 > ACCESS_RADIUS*ACCESS_RADIUS ||
            dx*dx + dy1*dy1 > ACCESS_RADIUS*ACCESS_RADIUS) return false;
    }
    return true;
}

static void render_band(uint8_t *pixels, unsigned top, const line_t *lines, size_t count)
{
    memset(pixels, 0, SIDE*BAND*2);
    for (size_t i = 0; i < count; ++i) {
        const line_t *l = &lines[i];
        unsigned bottom = l->y + 7*l->scale;
        if (top >= bottom || top+BAND <= l->y) continue;
        unsigned start = (SIDE - (strlen(l->text)*6-1)*l->scale)/2;
        for (size_t j = 0; l->text[j]; ++j) {
            const uint8_t *rows = glyph(l->text[j]);
            unsigned x = start + (unsigned)j*6*l->scale;
            for (unsigned y = top > l->y ? top : l->y; y < top+BAND && y < bottom; ++y) {
                uint8_t bits = rows[(y-l->y)/l->scale];
                for (unsigned col = 0; col < 5; ++col) if (bits & (16u >> col)) {
                    for (unsigned bx = 0; bx < l->scale; ++bx) {
                        size_t pos = 2*((y-top)*SIDE + x + col*l->scale + bx);
                        pixels[pos] = (uint8_t)(l->color >> 8); /* RGB565, MSB first */
                        pixels[pos+1] = (uint8_t)l->color;
                    }
                }
            }
        }
    }
}

static esp_err_t device_present(const line_t *lines, size_t count);

static esp_err_t ap_page(const char *ssid, const char *password, const char *title)
{
    const line_t lines[] = {
        {title,34,2,AQUA}, {"SSID",64,2,AQUA}, {ssid,83,2,WHITE},
        {"PASSWORD",111,2,AQUA}, {password,130,3,WHITE}, {"http://",163,2,AQUA},
        {DIRECT_HOTSPOT_HOST "/",183,2,WHITE},
    };
    if (!layout_ok(lines, COUNT(lines))) return ESP_ERR_INVALID_ARG;
    return device_present(lines, COUNT(lines));
}

esp_err_t direct_display_ap(const char *ssid, const char *password)
{
    return ap_page(ssid, password, "CONFIG MODE");
}

esp_err_t direct_display_ap_voice(const char *ssid, const char *password)
{
    return ap_page(ssid, password, "VOICE: CONFIG");
}

static esp_err_t ai_page(const char *status, const char *feedback, const char *remote, uint16_t color)
{
    line_t lines[5] = {
        {"DUCKCLAW",remote ? 38 : 66,2,AQUA}, {"AI MODE",96,3,WHITE}, {status,145,2,AQUA},
    };
    size_t count = 3;
    if (remote) lines[count++] = (line_t){remote,64,2,color};
    if (feedback) lines[count++] = (line_t){feedback,176,2,WHITE};
    if (!layout_ok(lines, count)) return ESP_ERR_INVALID_ARG;
    return device_present(lines, count);
}

esp_err_t direct_display_ai_feedback(const char *status, const char *feedback, direct_ble_remote_link_t remote)
{
    switch (remote) {
    case DIRECT_BLE_REMOTE_OFFLINE: return ai_page(status, feedback, "REMOTE OFFLINE", 0xa534);
    case DIRECT_BLE_REMOTE_CONNECTING: return ai_page(status, feedback, "REMOTE CONNECTING", 0xfd20);
    case DIRECT_BLE_REMOTE_CONNECTED: return ai_page(status, feedback, "REMOTE CONNECTED", 0x7fe0);
    default: return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t direct_display_ai(const char *status)
{
    return ai_page(status, NULL, NULL, 0);
}

esp_err_t direct_display_pairing(const char *code, unsigned seconds)
{
    if (!direct_pairing_code_valid(code) || !seconds || seconds > DIRECT_PAIRING_TTL_S) return ESP_ERR_INVALID_ARG;
    char remaining[6];
    snprintf(remaining, sizeof(remaining), "%u:%02u", seconds / 60, seconds % 60);
    const line_t lines[] = {{"PAIR DUCK",46,2,AQUA}, {code,83,5,WHITE},
                            {remaining,135,3,WHITE}, {"MY DEVICES",178,2,AQUA}};
    if (!layout_ok(lines, COUNT(lines))) return ESP_ERR_INVALID_ARG;
    return device_present(lines, COUNT(lines));
}

esp_err_t direct_display_ble_pairing(const char *code, unsigned seconds)
{
    if (!code || strlen(code) != 6 || !seconds || seconds > 300) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < 6; ++i) if (code[i] < '0' || code[i] > '9') return ESP_ERR_INVALID_ARG;
    char remaining[6];
    snprintf(remaining, sizeof(remaining), "%u:%02u", seconds / 60, seconds % 60);
    const line_t lines[] = {{"BLE PAIR",46,2,AQUA}, {code,83,5,WHITE},
                            {remaining,135,3,WHITE}, {"LOCAL REMOTE",178,2,AQUA}};
    if (!layout_ok(lines, COUNT(lines))) return ESP_ERR_INVALID_ARG;
    return device_present(lines, COUNT(lines));
}

esp_err_t direct_display_chromecast(direct_ble_search_state_t state)
{
    const char *status;
    switch (state) {
    case DIRECT_BLE_SEARCHING: status = "SEARCHING"; break;
    case DIRECT_BLE_SEARCH_CONNECTING: status = "CONNECTING"; break;
    case DIRECT_BLE_SEARCH_PAIRING: status = "PAIRING"; break;
    case DIRECT_BLE_SEARCH_NOT_FOUND: status = "NOT FOUND"; break;
    case DIRECT_BLE_SEARCH_ERROR: status = "SEARCH ERROR"; break;
    case DIRECT_BLE_SEARCH_CONNECT_ERROR: status = "CONNECT ERROR"; break;
    case DIRECT_BLE_SEARCH_PAIR_ERROR: status = "PAIR ERROR"; break;
    case DIRECT_BLE_SEARCH_BUSY: status = "REMOTE BUSY"; break;
    default: return ESP_ERR_INVALID_ARG;
    }
    const bool guide = state == DIRECT_BLE_SEARCHING;
    const bool wait = state == DIRECT_BLE_SEARCH_CONNECTING || state == DIRECT_BLE_SEARCH_PAIRING;
    const line_t lines[] = {{"CHROMECAST",58,2,AQUA}, {status,94,2,WHITE},
                            {guide ? "HOLD" : wait ? "PLEASE WAIT" : "TRY AGAIN",134,2,AQUA},
                            {"HOME + BACK",162,2,WHITE}};
    const size_t count = guide ? COUNT(lines) : COUNT(lines) - 1;
    if (!layout_ok(lines, count)) return ESP_ERR_INVALID_ARG;
    return device_present(lines, count);
}

#ifndef DIRECT_DISPLAY_RENDER_TEST
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BACKLIGHT GPIO_NUM_38
static DMA_ATTR uint8_t strip[SIDE*BAND*2];
static esp_lcd_panel_io_handle_t io;
static esp_lcd_panel_handle_t panel;
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static bool in_use, ready, failed;
#define LCD_TRY(op) do { esp_err_t e_ = (op); if (e_ != ESP_OK) return e_; } while (0)

static esp_err_t initialize(void)
{
    /* LCD owns SPI3 exclusively. Do not reset an occupied bus, and never
     * allocate an LEDC timer/channel: the motion worker owns LEDC timer 0 and
     * channels 0..4 for the neck and four leg/foot servos. */
    const spi_bus_config_t bus = {
        .sclk_io_num = 48, .mosi_io_num = 45, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = sizeof(strip),
    };
    const esp_lcd_panel_io_spi_config_t iface = {
        .dc_gpio_num = 47, .cs_gpio_num = -1, .pclk_hz = 40000000,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .spi_mode = 3, .trans_queue_depth = 1,
    };
    const esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = 1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    const gpio_config_t backlight = {
        .pin_bit_mask = UINT64_C(1) << BACKLIGHT, .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    LCD_TRY(gpio_set_level(BACKLIGHT, 0)); /* preload low before selecting the GPIO mux */
    LCD_TRY(gpio_config(&backlight));
    LCD_TRY(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    LCD_TRY(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &iface, &io));
    LCD_TRY(esp_lcd_new_panel_st7789(io, &dev, &panel));
    LCD_TRY(esp_lcd_panel_reset(panel));
    vTaskDelay(pdMS_TO_TICKS(200));
    LCD_TRY(esp_lcd_panel_init(panel));
    vTaskDelay(pdMS_TO_TICKS(200));
    LCD_TRY(esp_lcd_panel_invert_color(panel, true));
    LCD_TRY(esp_lcd_panel_swap_xy(panel, false));
    LCD_TRY(esp_lcd_panel_mirror(panel, false, false));
    LCD_TRY(esp_lcd_panel_set_gap(panel, 0, 0));
    LCD_TRY(esp_lcd_panel_disp_on_off(panel, true));
    vTaskDelay(pdMS_TO_TICKS(100));
    ready = true;
    return ESP_OK;
}

static esp_err_t draw_frame(const line_t *lines, size_t count)
{
    if (!ready) LCD_TRY(initialize());
    LCD_TRY(gpio_set_level(BACKLIGHT, 0)); /* Never expose an old AP PIN during BLE repaint. */
    for (unsigned y = 0; y < SIDE; y += BAND) {
        render_band(strip, y, lines, count);
        LCD_TRY(esp_lcd_panel_draw_bitmap(panel, 0, y, SIDE, y+BAND, strip));
        /* Documented synchronous fence: waits for every queued color transfer;
         * command -1, no parameters -> no bytes issued. Buffer is static DMA
         * RAM and is not touched again until this call succeeds. */
        LCD_TRY(esp_lcd_panel_io_tx_param(io, -1, NULL, 0));
    }
    return gpio_set_level(BACKLIGHT, 1);
}

static esp_err_t device_present(const line_t *lines, size_t count)
{
    taskENTER_CRITICAL(&guard);
    const bool unavailable = in_use || failed;
    if (!unavailable) in_use = true;
    taskEXIT_CRITICAL(&guard);
    if (unavailable) return ESP_ERR_INVALID_STATE;
    esp_err_t err = draw_frame(lines, count);
    /* No retries after an IO error: even if the last fence failed, no task
     * will touch the DMA buffer, panel IO or bus until reset. Leave BL off. */
    if (err != ESP_OK) (void)gpio_set_level(BACKLIGHT, 0);
    taskENTER_CRITICAL(&guard);
    in_use = false;
    failed = err != ESP_OK;
    taskEXIT_CRITICAL(&guard);
    return err;
}
#endif
