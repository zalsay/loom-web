#include "direct_ble.h"

#include <stddef.h>
#include <string.h>

#include "direct_app.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "sdkconfig.h"
#include "services/gap/ble_svc_gap.h"

#if !CONFIG_BT_NIMBLE_SM_SC || !CONFIG_BT_NIMBLE_SM_SC_ONLY || \
    CONFIG_BT_NIMBLE_SM_LEGACY || CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS || \
    !CONFIG_BT_NIMBLE_NVS_PERSIST || CONFIG_BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION
#error "FlashDuck requires persisted Secure Connections bonds and manual repeat-pairing admission"
#endif

/* Declared this way by the ESP-IDF NimBLE examples. */
void ble_store_config_init(void);

#define DUCK_CONN_NONE UINT16_MAX
#define DUCK_LTK_BYTES 16
#define DUCK_BOND_OUR  0x01u
#define DUCK_BOND_PEER 0x02u
#define DUCK_BOND_BOTH (DUCK_BOND_OUR | DUCK_BOND_PEER)
#define DUCK_UUID(n) BLE_UUID128_INIT(0x8e, 0xda, 0x91, 0xb7, 0x04, 0x42, 0x15, 0x9d, \
                                     0xa5, 0x4c, 0x0b, 0x2e, (n), 0x1c, 0x5d, 0x5b)

static const char *const TAG = "duck_ble";
static const ble_uuid128_t s_service_uuid = DUCK_UUID(0x00);
static const ble_uuid128_t s_pair_uuid = DUCK_UUID(0x01);
static const ble_uuid128_t s_move_uuid = DUCK_UUID(0x02);

/* Start options are set before creating the worker. All connection, key and
 * advertising state belongs to the single NimBLE host event task. */
static portMUX_TYPE s_start_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_start_requested;
static bool s_pairing;
static uint32_t s_passkey;
static uint8_t s_own_addr_type;
static uint16_t s_conn = DUCK_CONN_NONE;
static bool s_bonds_cleared;
static bool s_closed;
static bool s_passkey_injected;
static bool s_control_secure;
static bool s_store_failed;
static unsigned s_key_writes;
static ble_addr_t s_written_addr;
static ble_store_write_fn *s_store_write;

static int gap_event(struct ble_gap_event *event, void *arg);

static bool identity_valid(const ble_addr_t *addr)
{
    static const uint8_t zero[6];
    /* peer_id_addr is the normalized identity type 0 (public) or 1
     * (random static). Never make a transient private address the identity. */
    return (addr->type == BLE_ADDR_PUBLIC ||
            (addr->type == BLE_ADDR_RANDOM && (addr->val[5] & 0xc0u) == 0xc0u)) &&
           memcmp(addr->val, zero, sizeof(zero)) != 0;
}

static bool same_identity(const ble_addr_t *a, const ble_addr_t *b)
{
    return a->type == b->type && memcmp(a->val, b->val, sizeof(a->val)) == 0;
}

static void peer_id(const ble_addr_t *addr, uint8_t id[7])
{
    id[0] = addr->type;
    memcpy(id + 1, addr->val, sizeof(addr->val));
}

static bool key_is_secure(const struct ble_store_value_sec *key)
{
    return key->ltk_present && key->authenticated && key->sc &&
           key->key_size == DUCK_LTK_BYTES;
}

static bool keys_are_secure(const ble_addr_t *addr)
{
    struct ble_store_key_sec lookup = { .peer_addr = *addr };
    struct ble_store_value_sec key;
    return identity_valid(addr) &&
           ble_store_read_our_sec(&lookup, &key) == 0 && key_is_secure(&key) &&
           ble_store_read_peer_sec(&lookup, &key) == 0 && key_is_secure(&key);
}

static bool app_allows(const ble_addr_t *addr)
{
    uint8_t id[7];
    if (!identity_valid(addr)) {
        return false;
    }
    peer_id(addr, id);
    return direct_app_peer_allowed(id);
}

static bool link_is_secure(const struct ble_gap_conn_desc *desc)
{
    return desc->sec_state.encrypted && desc->sec_state.authenticated &&
           desc->sec_state.bonded && desc->sec_state.key_size == DUCK_LTK_BYTES;
}

/* ENC_CHANGE follows persistence in this pinned NimBLE, but the stack does
 * not propagate failures from ble_store_write_{our,peer}_sec into that event.
 * Require successful writes as well as matching authenticated SC LTKs. No
 * new key writes (even for an authorized identity) are allowed in control. */
static int record_store_write(int type, const union ble_store_value *value)
{
    unsigned key_bit = 0;
    if (type == BLE_STORE_OBJ_TYPE_OUR_SEC) {
        key_bit = DUCK_BOND_OUR;
    } else if (type == BLE_STORE_OBJ_TYPE_PEER_SEC) {
        key_bit = DUCK_BOND_PEER;
    }
    if (key_bit != 0) {
        if (!s_pairing || s_closed || s_conn == DUCK_CONN_NONE ||
            !s_passkey_injected) {
            return BLE_HS_EAUTHEN;
        }
        if (s_store_failed || !identity_valid(&value->sec.peer_addr) ||
            !key_is_secure(&value->sec) ||
            (s_key_writes != 0 && !same_identity(&s_written_addr, &value->sec.peer_addr))) {
            s_store_failed = true;
            return BLE_HS_EAUTHEN;
        }
    }
    const int rc = s_store_write(type, value);
    if (key_bit != 0) {
        if (rc == 0) {
            s_written_addr = value->sec.peer_addr;
            s_key_writes |= key_bit;
        } else {
            s_store_failed = true;
        }
    }
    return rc;
}

static int pairing_access(uint16_t conn, uint16_t attr,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (!s_pairing || conn != s_conn || ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    /* The read is a way to request system pairing, not a source of secrets.
     * The app typically reboots after secure bonding, before READ returns. */
    const uint8_t ready = 1;
    return os_mbuf_append(ctxt->om, &ready, sizeof(ready)) == 0 ?
           0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int motion_access(uint16_t conn, uint16_t attr,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (s_pairing || s_closed || conn != s_conn ||
        ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    struct ble_gap_conn_desc desc;
    if (!s_control_secure || ble_gap_conn_find(conn, &desc) != 0 ||
        !link_is_secure(&desc) || !keys_are_secure(&desc.peer_id_addr) ||
        !app_allows(&desc.peer_id_addr)) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    uint8_t direction;
    if (OS_MBUF_PKTLEN(ctxt->om) != 1 ||
        os_mbuf_copydata(ctxt->om, 0, 1, &direction) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (direction > 2) {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
    return direct_app_move(direction) ? 0 : BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_chr_def s_characteristics[] = {
    {
        .uuid = &s_pair_uuid.u,
        .access_cb = pairing_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN,
        .min_key_size = DUCK_LTK_BYTES,
    },
    {
        .uuid = &s_move_uuid.u,
        .access_cb = motion_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
        .min_key_size = DUCK_LTK_BYTES,
    },
    { 0 },
};

static const struct ble_gatt_svc_def s_services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &s_service_uuid.u,
      .characteristics = s_characteristics },
    { 0 },
};

static void advertise(void)
{
    if (s_closed || s_conn != DUCK_CONN_NONE || ble_gap_adv_active()) {
        return;
    }
    ble_uuid128_t service = s_service_uuid;
    const struct ble_hs_adv_fields advertisement = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &service,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    const struct ble_hs_adv_fields scan_response = {
        .name = (const uint8_t *)DIRECT_BLE_NAME,
        .name_len = sizeof(DIRECT_BLE_NAME) - 1,
        .name_is_complete = 1,
    };
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    int rc = ble_gap_adv_set_fields(&advertisement);
    if (rc == 0) {
        rc = ble_gap_adv_rsp_set_fields(&scan_response);
    }
    if (rc == 0) {
        rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                               &params, gap_event, NULL);
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "Advertising start failed: %d", rc);
    }
}

static void disconnect_peer(uint16_t handle)
{
    const int rc = ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    if (rc != 0 && rc != BLE_HS_ENOTCONN && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "Disconnect failed: %d", rc);
    }
}

static void encryption_changed(uint16_t conn, int status)
{
    if (conn != s_conn || s_closed) {
        disconnect_peer(conn);
        return;
    }
    s_control_secure = false;
    struct ble_gap_conn_desc desc;
    const bool secure = status == 0 && ble_gap_conn_find(conn, &desc) == 0 &&
                        link_is_secure(&desc) && keys_are_secure(&desc.peer_id_addr);
    if (!s_pairing) {
        if (secure && app_allows(&desc.peer_id_addr)) {
            s_control_secure = true;
        } else {
            disconnect_peer(conn);
        }
        return;
    }
    if (!secure || !s_passkey_injected || s_store_failed ||
        s_key_writes != DUCK_BOND_BOTH || !same_identity(&s_written_addr, &desc.peer_id_addr)) {
        /* A wrong passcode may retry within the app's window; a partial
         * NVS write may not (do not ever reuse a half-persisted bond). */
        if (s_store_failed || s_key_writes != 0) {
            s_closed = true;
            s_passkey = 0;
            ESP_LOGW(TAG, "Pairing bond not confirmed");
        }
        disconnect_peer(conn);
        return;
    }

    uint8_t id[7];
    peer_id(&desc.peer_id_addr, id);
    s_closed = true;
    s_passkey = 0;
    const esp_err_t rc = direct_app_pair_complete(id);
    if (rc != ESP_OK) {
        ESP_LOGW(TAG, "Pairing not committed by application: %s", esp_err_to_name(rc));
    }
    disconnect_peer(conn);
}

static void reset_connection_state(void)
{
    s_conn = DUCK_CONN_NONE;
    s_control_secure = false;
    s_passkey_injected = false;
    s_store_failed = false;
    s_key_writes = 0;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT: {
        if (event->connect.status != 0) {
            advertise();
            break;
        }
        const uint16_t handle = event->connect.conn_handle;
        struct ble_gap_conn_desc desc;
        if (s_closed || s_conn != DUCK_CONN_NONE ||
            ble_gap_conn_find(handle, &desc) != 0 ||
            (!s_pairing && (!keys_are_secure(&desc.peer_id_addr) ||
                            !app_allows(&desc.peer_id_addr)))) {
            disconnect_peer(handle);
            break;
        }
        s_conn = handle;
        const int rc = ble_gap_security_initiate(handle);
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            disconnect_peer(handle);
        }
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle == s_conn) {
            reset_connection_state();
        }
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        encryption_changed(event->enc_change.conn_handle, event->enc_change.status);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* If a phone forgot the bond, use AP recovery. Never weaken or
         * replace the established pairing on a repeat request. */
        disconnect_peer(event->repeat_pairing.conn_handle);
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        const uint16_t handle = event->passkey.conn_handle;
        const uint8_t action = event->passkey.params.action;
        if (!s_pairing || s_closed || handle != s_conn || s_passkey_injected ||
            action != BLE_SM_IOACT_DISP) {
            disconnect_peer(handle);
            break;
        }
        struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = s_passkey };
        s_passkey_injected = true;
        if (ble_sm_inject_io(handle, &io) != 0) {
            s_passkey_injected = false;
            disconnect_peer(handle);
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

static void host_reset(int reason)
{
    if (s_pairing && (s_store_failed || s_key_writes != 0)) {
        s_closed = true;
        s_passkey = 0;
    }
    reset_connection_state();
    ESP_LOGW(TAG, "Host reset: %d", reason);
}

static void host_sync(void)
{
    if (s_closed) {
        return;
    }
    if (s_pairing && !s_bonds_cleared) {
        /* Only an explicitly armed AP operation can delete old keys; never
         * delete keys on a normal BLE boot or key-store overflow. */
        const int rc = ble_store_clear();
        if (rc != 0) {
            s_closed = true;
            s_passkey = 0;
            ESP_LOGW(TAG, "Cannot clear prior bonds: %d", rc);
            return;
        }
        s_bonds_cleared = true;
    }
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "No usable local BLE identity: %d", rc);
        return;
    }
    advertise();
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void start_task(void *arg)
{
    (void)arg;
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE init failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    ble_hs_cfg.reset_cb = host_reset;
    ble_hs_cfg.sync_cb = host_sync;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    /* The round-robin status handler would discard keys on capacity errors. */
    ble_hs_cfg.store_status_cb = NULL;
    s_store_write = ble_hs_cfg.store_write_cb;
    ble_hs_cfg.store_write_cb = record_store_write;
    ble_svc_gap_init();
    int rc = ble_svc_gap_device_name_set(DIRECT_BLE_NAME);
    if (rc == 0) {
        rc = ble_gatts_count_cfg(s_services);
    }
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_services);
    }
    if (rc == 0 && s_store_write != NULL) {
        nimble_port_freertos_init(host_task);
    } else {
        ESP_LOGE(TAG, "GATT or bond-store initialization failed: %d", rc);
        (void)nimble_port_deinit();
    }
    vTaskDelete(NULL);
}

esp_err_t direct_ble_start(bool pairing, uint32_t passkey)
{
    if (pairing && passkey > 999999u) {
        return ESP_ERR_INVALID_ARG;
    }
    bool start = false;
    taskENTER_CRITICAL(&s_start_lock);
    if (!s_start_requested) {
        s_start_requested = true;
        s_pairing = pairing;
        s_passkey = pairing ? passkey : 0;
        start = true;
    }
    taskEXIT_CRITICAL(&s_start_lock);
    if (!start) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xTaskCreate(start_task, "duck_ble_init", 4096, NULL,
                    tskIDLE_PRIORITY + 2, NULL) != pdPASS) {
        taskENTER_CRITICAL(&s_start_lock);
        s_start_requested = false;
        s_passkey = 0;
        taskEXIT_CRITICAL(&s_start_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
