#include "direct_wifi.h"

#include <string.h>
#include "duck_json.h"
#include "duck_port.h"
#include "nvs.h"
#include "nvs_flash.h"

/* One NVS record for all profiles and the selected ID. The old keys are
 * read-only fallbacks; never overwrite model credentials or device identity. */
#define WIFI_V1_KEY "web_wifi_v1"
#define WIFI_V2_KEY "web_wifi_v2"
#define WIFI_VERSION 2

typedef struct {
    uint8_t version;
    uint8_t selected;
    uint8_t used;
    direct_wifi_config_t slots[DIRECT_WIFI_PROFILE_MAX];
} wifi_store_t;

_Static_assert(DIRECT_WIFI_PROFILE_MAX == 8 && sizeof(direct_wifi_config_t) == 97 &&
               sizeof(wifi_store_t) == 779, "Wi-Fi v2 on-flash layout");

void direct_wifi_clear(void *buffer, size_t size)
{
    volatile unsigned char *p = buffer;
    while (size--) *p++ = 0;
}

static bool valid(const char *ssid, const char *password)
{
    if (!duck_port_text_valid(ssid, 32, false)) return false;
    const size_t n = strnlen(password, 64);
    if (n < 8 || n > 63) return false;
    for (size_t i = 0; i < n; ++i) {
        if ((unsigned char)password[i] < 32 || (unsigned char)password[i] > 126) return false;
    }
    return true;
}

static bool occupied(const wifi_store_t *store, uint8_t id)
{
    return (store->used & (1u << id)) != 0;
}

static void put_profile(wifi_store_t *store, uint8_t id, const direct_wifi_config_t *config)
{
    direct_wifi_config_t *slot = &store->slots[id];
    direct_wifi_clear(slot, sizeof(*slot));
    strcpy(slot->ssid, config->ssid);
    strcpy(slot->password, config->password);
    if (!store->used) store->selected = id;
    store->used |= 1u << id;
}

static bool store_valid(const wifi_store_t *store)
{
    if (store->version != WIFI_VERSION) return false;
    if (!store->used) return store->selected == DIRECT_WIFI_NO_PROFILE;
    if (store->selected >= DIRECT_WIFI_PROFILE_MAX || !occupied(store, store->selected)) return false;
    for (uint8_t i = 0; i < DIRECT_WIFI_PROFILE_MAX; ++i) {
        if (!occupied(store, i)) continue;
        const direct_wifi_config_t *slot = &store->slots[i];
        if (!valid(slot->ssid, slot->password)) return false;
        for (uint8_t j = 0; j < i; ++j) {
            if (occupied(store, j) && !strcmp(slot->ssid, store->slots[j].ssid)) return false;
        }
    }
    return true;
}

static bool unusable_old(esp_err_t err)
{
    return err == ESP_ERR_NVS_NOT_FOUND || err == ESP_ERR_NVS_INVALID_LENGTH || err == ESP_ERR_NVS_TYPE_MISMATCH;
}

static esp_err_t read_legacy(nvs_handle_t h, const char *key, char *out, size_t capacity)
{
    size_t n = capacity;
    const esp_err_t err = nvs_get_str(h, key, out, &n);
    if (err != ESP_OK) return err;
    return n > 1 && n <= capacity && strnlen(out, n) == n - 1 ? ESP_OK : ESP_ERR_NVS_INVALID_LENGTH;
}

static esp_err_t read_old(nvs_handle_t h, wifi_store_t *store)
{
    direct_wifi_config_t old = {0};
    size_t n = 0;
    esp_err_t err = nvs_get_blob(h, WIFI_V1_KEY, NULL, &n);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = read_legacy(h, "ssid", old.ssid, sizeof(old.ssid));
        if (err == ESP_OK) err = read_legacy(h, "psk", old.password, sizeof(old.password));
    } else if (err == ESP_OK) {
        if (n == sizeof(old)) err = nvs_get_blob(h, WIFI_V1_KEY, &old, &n);
        if (err == ESP_OK && n != sizeof(old)) err = ESP_ERR_NVS_INVALID_LENGTH;
    }
    if (err == ESP_OK && valid(old.ssid, old.password)) put_profile(store, 0, &old);
    direct_wifi_clear(&old, sizeof(old));
    return unusable_old(err) ? ESP_OK : err;
}

static esp_err_t read_store(nvs_handle_t h, wifi_store_t *store)
{
    /* Probe size first: a present index with missing data must not be treated as
     * an absent key if the subsequent data read also reports NOT_FOUND. */
    size_t n = 0;
    esp_err_t err = nvs_get_blob(h, WIFI_V2_KEY, NULL, &n);
    if (err == ESP_ERR_NVS_NOT_FOUND) return read_old(h, store);
    if (err == ESP_OK) {
        if (n != sizeof(*store)) return ESP_ERR_INVALID_STATE;
        err = nvs_get_blob(h, WIFI_V2_KEY, store, &n);
        if (err == ESP_OK) return n == sizeof(*store) && store_valid(store) ? ESP_OK : ESP_ERR_INVALID_STATE;
        if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_ERR_INVALID_STATE;
    }
    if (err == ESP_ERR_NVS_INVALID_LENGTH || err == ESP_ERR_NVS_TYPE_MISMATCH) return ESP_ERR_INVALID_STATE;
    return err;
}

static esp_err_t open_store(nvs_open_mode_t mode, wifi_store_t *store, nvs_handle_t *h)
{
    memset(store, 0, sizeof(*store));
    store->version = WIFI_VERSION;
    store->selected = DIRECT_WIFI_NO_PROFILE;
    esp_err_t err = nvs_flash_init_partition(DIRECT_AGENT_PARTITION);
    if (err != ESP_OK) return err;
    err = nvs_open_from_partition(DIRECT_AGENT_PARTITION, DIRECT_AGENT_NAMESPACE, mode, h);
    if (mode == NVS_READONLY && err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    err = read_store(*h, store);
    if (err != ESP_OK || mode == NVS_READONLY) nvs_close(*h);
    return err;
}

static esp_err_t commit_store(nvs_handle_t h, const wifi_store_t *store)
{
    const esp_err_t err = nvs_set_blob(h, WIFI_V2_KEY, store, sizeof(*store));
    return err == ESP_OK ? nvs_commit(h) : err;
}

esp_err_t direct_wifi_load(direct_wifi_config_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    direct_wifi_clear(out, sizeof(*out));
    wifi_store_t store;
    nvs_handle_t h;
    esp_err_t err = open_store(NVS_READONLY, &store, &h);
    if (err == ESP_OK) {
        if (store.selected == DIRECT_WIFI_NO_PROFILE) err = ESP_ERR_NOT_FOUND;
        else {
            strcpy(out->ssid, store.slots[store.selected].ssid);
            strcpy(out->password, store.slots[store.selected].password);
        }
    }
    direct_wifi_clear(&store, sizeof(store));
    return err;
}

esp_err_t direct_wifi_list(direct_wifi_profile_t out[DIRECT_WIFI_PROFILE_MAX], size_t *count, uint8_t *selected)
{
    if (!out || !count || !selected) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out) * DIRECT_WIFI_PROFILE_MAX);
    *count = 0;
    *selected = DIRECT_WIFI_NO_PROFILE;
    wifi_store_t store;
    nvs_handle_t h;
    const esp_err_t err = open_store(NVS_READONLY, &store, &h);
    if (err == ESP_OK) {
        *selected = store.selected;
        for (uint8_t id = 0; id < DIRECT_WIFI_PROFILE_MAX; ++id) {
            if (!occupied(&store, id)) continue;
            out[*count].id = id;
            strcpy(out[*count].ssid, store.slots[id].ssid);
            ++*count;
        }
    }
    direct_wifi_clear(&store, sizeof(store));
    return err;
}

esp_err_t direct_wifi_save(const direct_wifi_config_t *config, uint8_t *id)
{
    if (!id) return ESP_ERR_INVALID_ARG;
    *id = DIRECT_WIFI_NO_PROFILE;
    if (!config || !valid(config->ssid, config->password)) return ESP_ERR_INVALID_ARG;
    wifi_store_t store;
    nvs_handle_t h;
    esp_err_t err = open_store(NVS_READWRITE, &store, &h);
    if (err == ESP_OK) {
        uint8_t slot = DIRECT_WIFI_NO_PROFILE;
        for (uint8_t i = 0; i < DIRECT_WIFI_PROFILE_MAX; ++i) {
            if (occupied(&store, i)) {
                if (!strcmp(store.slots[i].ssid, config->ssid)) {
                    slot = i;
                    break;
                }
            } else if (slot == DIRECT_WIFI_NO_PROFILE) {
                slot = i;
            }
        }
        if (slot == DIRECT_WIFI_NO_PROFILE) err = ESP_ERR_NO_MEM;
        else {
            put_profile(&store, slot, config);
            err = commit_store(h, &store);
            if (err == ESP_OK) *id = slot;
        }
        nvs_close(h);
    }
    direct_wifi_clear(&store, sizeof(store));
    return err;
}

esp_err_t direct_wifi_select(uint8_t id)
{
    if (id >= DIRECT_WIFI_PROFILE_MAX) return ESP_ERR_INVALID_ARG;
    wifi_store_t store;
    nvs_handle_t h;
    esp_err_t err = open_store(NVS_READWRITE, &store, &h);
    if (err == ESP_OK) {
        if (!occupied(&store, id)) err = ESP_ERR_NOT_FOUND;
        else {
            store.selected = id;
            err = commit_store(h, &store);
        }
        nvs_close(h);
    }
    direct_wifi_clear(&store, sizeof(store));
    return err;
}

esp_err_t direct_wifi_parse(const char *body, size_t size, direct_wifi_config_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!size || size > DIRECT_WIFI_JSON_MAX || memchr(body, '\0', size)) return ESP_ERR_INVALID_ARG;
    cJSON *root = duck_port_parse_json(body);
    cJSON *ssid = cJSON_GetObjectItemCaseSensitive(root, "ssid");
    cJSON *password = cJSON_GetObjectItemCaseSensitive(root, "password");
    const bool ok = cJSON_IsObject(root) && cJSON_GetArraySize(root) == 2 &&
        cJSON_IsString(ssid) && cJSON_IsString(password) && valid(ssid->valuestring, password->valuestring);
    if (ok) {
        strcpy(out->ssid, ssid->valuestring);
        strcpy(out->password, password->valuestring);
    }
    if (cJSON_IsString(password) && password->valuestring) {
        direct_wifi_clear(password->valuestring, strlen(password->valuestring));
    }
    cJSON_Delete(root);
    return ok ? ESP_OK : ESP_ERR_INVALID_ARG;
}
