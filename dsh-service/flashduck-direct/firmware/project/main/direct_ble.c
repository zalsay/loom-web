#include "direct_ble.h"

#include <stddef.h>
#include <string.h>

#include "direct_app.h"
#include "direct_chromecast_adv.h"
#include "direct_chromecast_input.h"
#include "direct_remote_actions.h"
#include "direct_turn.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <stdio.h>
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/ble_gatt.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "mbedtls/platform_util.h"
#include "sdkconfig.h"
#include "services/gap/ble_svc_gap.h"

#ifdef FLASHDUCK_CHROMECAST_SMP_TRACE
#include "host/ble_l2cap.h"
#include "nimble/hci_common.h"
#endif

#if !CONFIG_BT_NIMBLE_SM_SC || \
    CONFIG_BT_NIMBLE_SM_SC_ONLY != 1 || CONFIG_BT_NIMBLE_SM_LVL != 3 || \
    CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS || !CONFIG_BT_NIMBLE_NVS_PERSIST || \
    CONFIG_BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION || !CONFIG_BT_NIMBLE_ROLE_CENTRAL || \
    !CONFIG_BT_NIMBLE_GATT_CLIENT || CONFIG_BT_NIMBLE_MAX_CONNECTIONS != 2
#error "FlashDuck requires persisted Secure Connections bonds and manual repeat-pairing admission"
#endif

/* ESP-IDF 6.0.1 also calls this from its privacy initialization. */
void ble_store_config_init(void);
void __real_ble_store_config_init(void);
#if MYNEWT_VAL(BLE_HS_PVCY) && !MYNEWT_VAL(BLE_HOST_BASED_PRIVACY)
/* Pinned NimBLE's store deletion does not remove controller resolving-list
 * entries. Unlike ble_gap_unpair(), this helper never remaps the address. */
int ble_hs_pvcy_remove_entry(uint8_t addr_type, const uint8_t *addr);
#endif

#define DUCK_CONN_NONE UINT16_MAX
#define DUCK_LTK_BYTES 16
#define DUCK_BOND_OUR  0x01u
#define DUCK_BOND_PEER 0x02u
#define DUCK_BOND_BOTH (DUCK_BOND_OUR | DUCK_BOND_PEER)
#define DUCK_UUID(n) BLE_UUID128_INIT(0x8e, 0xda, 0x91, 0xb7, 0x04, 0x42, 0x15, 0x9d, \
                                     0xa5, 0x4c, 0x0b, 0x2e, (n), 0x1c, 0x5d, 0x5b)

static const char *const TAG = "duck_ble";
#ifndef FLASHDUCK_WOODEN_DOG
static const ble_uuid128_t s_service_uuid = DUCK_UUID(0x00);
static const ble_uuid128_t s_pair_uuid = DUCK_UUID(0x01);
static const ble_uuid128_t s_move_uuid = DUCK_UUID(0x02);
static const ble_uuid128_t s_voice_uuid = DUCK_UUID(0x03);
static const ble_uuid128_t s_action_uuid = DUCK_UUID(0x04);
#endif

static bool s_has_peer;
static uint8_t s_peer_id[7];
#define BLE_PEER_NS "duck_ble_ai"
#define BLE_PEER_KEY "peer"

/* Start options are set before creating the worker. All connection, key and
 * advertising state belongs to the single NimBLE host event task. */
static portMUX_TYPE s_start_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_start_requested;
static bool s_ready, s_pair_allowed;
static int64_t s_until_us, s_attempt_until_us;
static struct ble_npl_callout s_attempt_timeout;
static uint32_t s_passkey;
#define PAIR_WINDOW_US (INT64_C(1000000) * DIRECT_BLE_PAIR_WINDOW_S)
static uint8_t s_own_addr_type;
static uint16_t s_conn = DUCK_CONN_NONE;
static uint16_t s_reject_conn = DUCK_CONN_NONE;

/* View/admission share s_start_lock; the actual central session is host-owned. */
#define SEARCH_RESULT_US INT64_C(10000000)
#define CC_CONNECT_MS 10000
#define CC_SETUP_MS 15000
#define CC_RECONNECT_CONNECT_MS 5000
#define CC_RECONNECT_SETUP_MS 5000
#define CC_RECONNECT_FIRST_MS 1000u
#define CC_RECONNECT_MIN_MS 4000u
#define CC_RECONNECT_MAX_MS 60000u
#ifdef FLASHDUCK_WOODEN_DOG
#define CC_PEER_NS "dog_cc_ble"
#else
#define CC_PEER_NS "duck_cc_ble"
#endif
#define CC_HID_UUID 0x1812
#define CC_ADV_CACHE 12
static struct ble_npl_event s_search_event;
static struct ble_npl_callout s_cc_timeout, s_cc_retry;
static unsigned s_cc_retry_ms = CC_RECONNECT_MIN_MS;
static direct_ble_search_state_t s_search_state;
static direct_ble_remote_link_t s_cc_link_view;
static int64_t s_search_result_until_us;
static bool s_cc_exclusive; /* While true, no peripheral enrollment or advertising. */
static bool s_cc_resuming;
typedef enum { CC_IDLE, CC_SCAN, CC_CONNECT, CC_VERIFY, CC_PAIR, CC_RESUME_ENC, CC_RESUME_HID,
               CC_LINKED, CC_RESTART, CC_CLOSING } cc_phase_t;
static cc_phase_t s_cc_phase;
static uint16_t s_cc_conn = DUCK_CONN_NONE;
static ble_addr_t s_cc_target, s_cc_bond, s_cc_written_addr;
static bool s_cc_has_identity, s_cc_storage_ok = true, s_cc_store_failed, s_cc_relaxed, s_cc_hid_seen;
static unsigned s_cc_key_writes, s_cc_pending_mask;
static bool s_cc_committing, s_cc_security_confirmed;
static union ble_store_value s_cc_pending[2];
static ble_addr_t s_cc_adv[CC_ADV_CACHE];
static unsigned s_cc_adv_count, s_cc_adv_next;
static const ble_uuid16_t s_cc_hid = BLE_UUID16_INIT(CC_HID_UUID);
static uint16_t s_cc_hid_start, s_cc_hid_end;
static bool s_cc_hid_ambiguous;

enum { CC_SMP_PAIR_REQ = 1, CC_SMP_PAIR_RSP = 2, CC_SMP_PAIR_FAIL = 5 };
#ifdef FLASHDUCK_CHROMECAST_SMP_TRACE
/* Diagnostic builds only. Observe the pinned host's complete TX messages and
 * initial RX ACL fragments; never change buffers or log during SMP. */
struct cc_smp_entry {
    bool tx;
    uint8_t op, io, auth, size, initiator, responder, failure;
};
static struct cc_smp_entry s_cc_smp_trace[24];
static unsigned s_cc_smp_count;

static bool cc_smp_tracing(uint16_t handle)
{
    return handle == s_cc_conn && (s_cc_phase == CC_VERIFY || s_cc_phase == CC_PAIR);
}

static void cc_smp_record(const struct os_mbuf *om, int offset, bool tx)
{
    if (s_cc_smp_count >= sizeof s_cc_smp_trace / sizeof *s_cc_smp_trace) return;
    struct cc_smp_entry item = { .tx = tx };
    if (os_mbuf_copydata(om, offset, 1, &item.op) != 0) return;
    if (item.op == CC_SMP_PAIR_REQ || item.op == CC_SMP_PAIR_RSP) {
        /* IO, OOB flag, authentication flags, key length and distribution
         * masks are negotiation metadata; no cryptographic payload is read. */
        uint8_t fields[6];
        if (os_mbuf_copydata(om, offset + 1, sizeof fields, fields) == 0) {
            item.io = fields[0];
            item.auth = fields[2];
            item.size = fields[3];
            item.initiator = fields[4];
            item.responder = fields[5];
        }
    } else if (item.op == CC_SMP_PAIR_FAIL) {
        (void)os_mbuf_copydata(om, offset + 1, 1, &item.failure);
    }
    s_cc_smp_trace[s_cc_smp_count++] = item;
}

int __real_ble_l2cap_rx(uint16_t handle, uint8_t pb, struct os_mbuf *om);
int __wrap_ble_l2cap_rx(uint16_t handle, uint8_t pb, struct os_mbuf *om)
{
    uint8_t cid[2];
    if (om && pb == BLE_HCI_PB_FIRST_FLUSH && cc_smp_tracing(handle) &&
        os_mbuf_copydata(om, 2, sizeof cid, cid) == 0 && cid[0] == BLE_L2CAP_CID_SM && cid[1] == 0) {
        cc_smp_record(om, 4, false);
    }
    return __real_ble_l2cap_rx(handle, pb, om);
}

static void cc_smp_trace_flush(void)
{
    for (unsigned i = 0; i < s_cc_smp_count; ++i) {
        const struct cc_smp_entry *item = &s_cc_smp_trace[i];
        const char *dir = item->tx ? "TX" : "RX";
        if (item->op == CC_SMP_PAIR_REQ || item->op == CC_SMP_PAIR_RSP) {
            ESP_LOGI(TAG, "Chromecast SMP %s op=0x%02x io=%u auth=0x%02x size=%u dist=0x%02x/0x%02x",
                     dir, item->op, item->io, item->auth, item->size, item->initiator, item->responder);
        } else if (item->op == CC_SMP_PAIR_FAIL) {
            ESP_LOGI(TAG, "Chromecast SMP %s op=0x%02x reason=0x%02x", dir, item->op, item->failure);
        } else {
            ESP_LOGI(TAG, "Chromecast SMP %s op=0x%02x", dir, item->op);
        }
    }
    s_cc_smp_count = 0;
}
#else
#define cc_smp_trace_flush() ((void)0)
#endif

/* The pinned host can fall back to Pair Request on PIN/KEY MISSING or an
 * unsolicited Security Request, even after encryption was restored. Only
 * explicit setup may send pairing packets on the outbound handle. NimBLE
 * holds its mutex here and transfers ownership of the TX mbuf. */
int __real_ble_sm_tx(uint16_t handle, struct os_mbuf *om);
int __wrap_ble_sm_tx(uint16_t handle, struct os_mbuf *om)
{
    if (handle != DUCK_CONN_NONE && handle == s_cc_conn && !s_cc_relaxed) {
        uint8_t op;
        if (!om || os_mbuf_copydata(om, 0, 1, &op) != 0 || op == CC_SMP_PAIR_REQ || op == CC_SMP_PAIR_RSP) {
            if (om) os_mbuf_free_chain(om);
            return BLE_HS_EAUTHEN;
        }
    }
#ifdef FLASHDUCK_CHROMECAST_SMP_TRACE
    if (om && cc_smp_tracing(handle)) cc_smp_record(om, 0, true);
#endif
    return __real_ble_sm_tx(handle, om);
}

static bool s_passkey_injected;
static bool s_control_secure;
static bool s_store_failed;
static unsigned s_key_writes;
static ble_addr_t s_written_addr;
static ble_store_write_fn *s_store_write;

static int __attribute__((unused)) gap_event(struct ble_gap_event *event, void *arg);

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

/* No automatic enrollment on missing/corrupt hardware identity. Only the
 * dedicated remote peer may be provisioned, never an existing binding. */
static esp_err_t load_peer(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(BLE_PEER_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    size_t size = sizeof(s_peer_id);
    err = nvs_get_blob(h, BLE_PEER_KEY, s_peer_id, &size);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK || size != sizeof(s_peer_id)) return ESP_FAIL;
    ble_addr_t peer = {.type = s_peer_id[0]};
    memcpy(peer.val, s_peer_id + 1, 6);
    if (!identity_valid(&peer)) return ESP_FAIL;
    s_has_peer = true;
    return ESP_OK;
}

static bool cc_load_bond(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(CC_PEER_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK) return false;
    uint8_t id[7];
    size_t size = sizeof(id);
    err = nvs_get_blob(h, BLE_PEER_KEY, id, &size);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK || size != sizeof(id)) return false;
    s_cc_bond.type = id[0];
    memcpy(s_cc_bond.val, id + 1, sizeof(s_cc_bond.val));
    s_cc_has_identity = identity_valid(&s_cc_bond);
    return s_cc_has_identity;
}

static bool cc_save_bond(const ble_addr_t *addr)
{
    nvs_handle_t h;
    if (nvs_open(CC_PEER_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    uint8_t id[7];
    peer_id(addr, id);
    esp_err_t err = nvs_set_blob(h, BLE_PEER_KEY, id, sizeof(id));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return false;
    s_cc_bond = *addr;
    s_cc_has_identity = true;
    return true;
}

static bool window_snapshot(int64_t *until, uint32_t *code)
{
    taskENTER_CRITICAL(&s_start_lock);
    const int64_t remaining = s_until_us - esp_timer_get_time();
    const bool open = s_ready && s_pair_allowed && remaining > 0;
    if (until) *until = open ? s_until_us : 0;
    if (code) *code = open ? s_passkey : 0;
    taskEXIT_CRITICAL(&s_start_lock);
    return open;
}

bool direct_ble_open_pairing(void)
{
    if (!direct_app_ai_active()) return false;
    /* NimBLE has synchronized by the time s_ready is true. Its controller
     * supplies hardware entropy; never log the code. */
    taskENTER_CRITICAL(&s_start_lock);
    const int64_t now = esp_timer_get_time();
    const bool open = s_ready && s_pair_allowed && !s_cc_exclusive && now >= s_until_us;
    if (open) {
        s_passkey = esp_random() % UINT32_C(1000000);
        s_until_us = now + PAIR_WINDOW_US;
    }
    taskEXIT_CRITICAL(&s_start_lock);
    return open;
}

bool direct_ble_pairing_view(char code[7], unsigned *seconds)
{
    int64_t until;
    uint32_t passkey;
    const bool open = window_snapshot(&until, &passkey);
    const int64_t remaining = until - esp_timer_get_time();
    if (!open || remaining <= 0) { code[0] = 0; *seconds = 0; return false; }
    (void)snprintf(code, 7, "%06u", (unsigned)passkey);
    *seconds = (unsigned)((remaining + 999999) / 1000000);
    return true;
}

static bool pairing_attempt(uint32_t *code)
{
    int64_t until;
    return s_attempt_until_us && direct_app_ai_active() &&
           window_snapshot(&until, code) && until == s_attempt_until_us;
}

static void close_pairing(void)
{
    taskENTER_CRITICAL(&s_start_lock);
    s_pair_allowed = false;
    s_until_us = 0;
    s_passkey = 0;
    taskEXIT_CRITICAL(&s_start_lock);
}

static bool save_peer(const uint8_t id[7])
{
    nvs_handle_t h;
    if (nvs_open(BLE_PEER_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(h, BLE_PEER_KEY, id, 7);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) { memcpy(s_peer_id, id, 7); s_has_peer = true; }
    return err == ESP_OK;
}

static bool app_allows(const ble_addr_t *addr)
{
    uint8_t id[7];
    if (!identity_valid(addr) || !s_has_peer) return false;
    peer_id(addr, id);
    return memcmp(s_peer_id, id, sizeof(s_peer_id)) == 0;
}

static bool link_is_secure(const struct ble_gap_conn_desc *desc)
{
    return desc->sec_state.encrypted && desc->sec_state.authenticated &&
           desc->sec_state.bonded && desc->sec_state.key_size == DUCK_LTK_BYTES;
}

static bool cc_identity_matches(const ble_addr_t *addr)
{
    return s_cc_has_identity && same_identity(addr, &s_cc_bond);
}

static bool cc_pair_key_allowed(const struct ble_store_value_sec *key)
{
    if (!key->ltk_present || key->key_size != DUCK_LTK_BYTES) return false;
#if CONFIG_BT_NIMBLE_SM_LEGACY
    /* This policy is only for the isolated central setup. Peripheral keys
     * still use key_is_secure() and every peripheral SMP request requires SC. */
    return true;
#else
    return key->sc;
#endif
}

static bool cc_read_keys(const ble_addr_t *addr, struct ble_store_value_sec *peer_key)
{
    const struct ble_store_key_sec lookup = { .peer_addr = *addr };
    struct ble_store_value_sec our, peer;
    const bool valid = identity_valid(addr) && !app_allows(addr) &&
                       ble_store_read_our_sec(&lookup, &our) == 0 && cc_pair_key_allowed(&our) &&
                       ble_store_read_peer_sec(&lookup, &peer) == 0 && cc_pair_key_allowed(&peer) &&
                       our.sc == peer.sc;
    if (valid && peer_key) *peer_key = peer;
    mbedtls_platform_zeroize(&our, sizeof our);
    mbedtls_platform_zeroize(&peer, sizeof peer);
    return valid;
}

static bool cc_address_unused(const ble_addr_t *addr)
{
    struct ble_store_key_sec lookup = { .peer_addr = *addr };
    struct ble_store_value_sec key;
    return !app_allows(addr) && ble_store_read_our_sec(&lookup, &key) == BLE_HS_ENOENT &&
           ble_store_read_peer_sec(&lookup, &key) == BLE_HS_ENOENT;
}

static bool cc_forget_keys(void)
{
    if (!s_cc_has_identity) return true;
    /* The identity in duck_cc_ble is an ownership marker, not a usable bond.
     * Keep it across retries so a partial cleanup remains safe to repeat. */
    if (!identity_valid(&s_cc_bond) || app_allows(&s_cc_bond)) return false;
#if MYNEWT_VAL(BLE_HS_PVCY) && !MYNEWT_VAL(BLE_HOST_BASED_PRIVACY)
    /* Do this before deleting keys so a controller error can be retried. */
    const int privacy = ble_hs_pvcy_remove_entry(s_cc_bond.type, s_cc_bond.val);
    if (privacy != 0 && privacy != BLE_HS_HCI_ERR(BLE_ERR_UNK_CONN_ID)) {
        ESP_LOGW(TAG, "Chromecast resolving-list cleanup failed: %d", privacy);
        return false;
    }
#endif
    const int rc = ble_store_util_delete_peer(&s_cc_bond);
    if (rc != 0 || !cc_address_unused(&s_cc_bond)) {
        /* A failed NVS update can leave the RAM store ahead of flash. */
        s_cc_storage_ok = false;
        ESP_LOGW(TAG, "Chromecast old bond cleanup failed; restart before retry: %d", rc);
        return false;
    }
    ESP_LOGI(TAG, "Chromecast old bond cleared; starting fresh pairing");
    return true;
}

static int cc_store_key(int type, unsigned bit, const union ble_store_value *value)
{
    const unsigned index = bit == DUCK_BOND_OUR ? 0 : 1;
    if (s_cc_committing && value == &s_cc_pending[index]) {
        /* NimBLE's store updates RAM before attempting a flash commit. */
        s_cc_key_writes |= bit;
        return s_store_write(type, value);
    }

    /* The host mutex is already held here: don't call public GAP/store APIs.
     * SMP may finish before GATT discovery. Stage in RAM, without installing
     * the key or its IRK, until we validate the HID link outside this callback. */
    const ble_addr_t *addr = &value->sec.peer_addr;
    if (!s_cc_exclusive || !s_cc_relaxed ||
        (s_cc_phase != CC_VERIFY && s_cc_phase != CC_PAIR) || s_cc_store_failed ||
        s_cc_conn == DUCK_CONN_NONE || s_conn != DUCK_CONN_NONE || s_reject_conn != DUCK_CONN_NONE ||
        !identity_valid(addr) || !cc_pair_key_allowed(&value->sec) || app_allows(addr) ||
        (s_cc_pending_mask & bit) != 0) {
        s_cc_store_failed = true;
        return BLE_HS_EAUTHEN;
    }
    s_cc_pending[index].sec = value->sec;
    s_cc_pending_mask |= bit;
    /* In this NimBLE version SMP ignores the store return value, but a
     * nonzero result here also prevents it from installing an unverified IRK. */
    return BLE_HS_EAGAIN;
}

static bool cc_commit_keys(const ble_addr_t *addr)
{
    if (s_cc_pending_mask != DUCK_BOND_BOTH ||
        s_cc_pending[0].sec.sc != s_cc_pending[1].sec.sc || !cc_address_unused(addr) ||
        (s_cc_has_identity && !cc_identity_matches(addr)) ||
        !same_identity(addr, &s_cc_pending[0].sec.peer_addr) ||
        !same_identity(addr, &s_cc_pending[1].sec.peer_addr)) return false;

    /* Record ownership before writing keys. Even if the board loses power
     * during either key write, the next request can clean up exactly this peer. */
    if (!cc_identity_matches(addr) && !cc_save_bond(addr)) return false;
    s_cc_written_addr = *addr;
    s_cc_committing = true;
    const int our = ble_store_write_our_sec(&s_cc_pending[0].sec);
    const int peer = our == 0 ? ble_store_write_peer_sec(&s_cc_pending[1].sec) : 0;
    s_cc_committing = false;
    if (our || peer) ESP_LOGW(TAG, "Chromecast bond store failed: our=%d peer=%d", our, peer);
    return our == 0 && peer == 0 && s_cc_key_writes == DUCK_BOND_BOTH && cc_read_keys(addr, NULL);
}

/* ENC_CHANGE follows persistence in this pinned NimBLE, but the stack does
 * not propagate failures from ble_store_write_{our,peer}_sec into that event.
 * Require successful writes as well as matching authenticated SC LTKs. No
 * new key writes (even for an authorized identity) are allowed in control. */
static int record_store_write(int type, const union ble_store_value *value)
{
    /* The central's IRK travels with its own key. Never let SMP's auxiliary
     * RPA cache write replace a peripheral peer's address mapping. */
    if (s_cc_exclusive && type == BLE_STORE_OBJ_TYPE_PEER_ADDR) return BLE_HS_EAUTHEN;
    if (s_cc_exclusive && (type == BLE_STORE_OBJ_TYPE_OUR_SEC || type == BLE_STORE_OBJ_TYPE_PEER_SEC)) {
        return cc_store_key(type, type == BLE_STORE_OBJ_TYPE_OUR_SEC ? DUCK_BOND_OUR : DUCK_BOND_PEER, value);
    }
    unsigned key_bit = 0;
    if (type == BLE_STORE_OBJ_TYPE_OUR_SEC) {
        key_bit = DUCK_BOND_OUR;
    } else if (type == BLE_STORE_OBJ_TYPE_PEER_SEC) {
        key_bit = DUCK_BOND_PEER;
    }
    if (key_bit != 0) {
        if (!pairing_attempt(NULL) || s_conn == DUCK_CONN_NONE || !s_passkey_injected) {
            return BLE_HS_EAUTHEN;
        }
        if (s_store_failed || !identity_valid(&value->sec.peer_addr) ||
            cc_identity_matches(&value->sec.peer_addr) || !key_is_secure(&value->sec) ||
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

void __wrap_ble_store_config_init(void)
{
    __real_ble_store_config_init();
    /* Static-to-dynamic NimBLE calls this again from privacy startup (also
     * after a host reset). Reinstall the gate every time, not before startup.
     * The status handler must never evict unrelated bonds on capacity errors. */
    ble_hs_cfg.store_status_cb = NULL;
    s_store_write = ble_hs_cfg.store_write_cb;
    if (s_store_write != NULL) ble_hs_cfg.store_write_cb = record_store_write;
}

#ifndef FLASHDUCK_WOODEN_DOG
static int pairing_access(uint16_t conn, uint16_t attr,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (!direct_app_ai_active() || conn != s_conn || ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR ||
        (!s_control_secure && !pairing_attempt(NULL))) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    /* The read is a way to request system pairing, not a source of secrets.
     * The app typically reboots after secure bonding, before READ returns. */
    const uint8_t ready = 1;
    return os_mbuf_append(ctxt->om, &ready, sizeof(ready)) == 0 ?
           0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int control_access(uint16_t conn, uint16_t attr,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (!direct_app_ai_active() || conn != s_conn ||
        ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    struct ble_gap_conn_desc desc;
    if (!s_control_secure || ble_gap_conn_find(conn, &desc) != 0 ||
        !link_is_secure(&desc) || !keys_are_secure(&desc.peer_id_addr) ||
        !app_allows(&desc.peer_id_addr)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;

    /* These admission APIs reserve the existing motion worker or the agent's
     * single voice slot. Nothing here drives PWM, records, or calls a model. */
    const size_t length = OS_MBUF_PKTLEN(ctxt->om);
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_action_uuid.u) == 0) {
        char payload[DIRECT_REMOTE_ACTION_MAX];
        direct_remote_control_t control;
        if (!length || length > sizeof(payload) || os_mbuf_copydata(ctxt->om, 0, length, payload))
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        const direct_remote_action_result_t result = direct_remote_parse_action(payload, length, &control);
        if (result != DIRECT_REMOTE_ACTION_OK) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        return direct_app_remote_action(&control) ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    uint8_t byte;
    if (length != 1 || os_mbuf_copydata(ctxt->om, 0, 1, &byte)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_voice_uuid.u) == 0) {
        if (byte != 1) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        return direct_turn_offer_remote_voice() ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    if (byte <= 2u) return direct_app_remote_move(byte) ? 0 : BLE_ATT_ERR_UNLIKELY;
    direct_remote_control_t control;
    if (!direct_remote_parse_gait_byte(byte, &control)) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    return direct_app_remote_action(&control) ? 0 : BLE_ATT_ERR_UNLIKELY;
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
        .access_cb = control_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
        .min_key_size = DUCK_LTK_BYTES,
    },
    {
        .uuid = &s_voice_uuid.u,
        .access_cb = control_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
        .min_key_size = DUCK_LTK_BYTES,
    },
    {
        .uuid = &s_action_uuid.u,
        .access_cb = control_access,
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
#endif

static void advertise(void)
{
#ifndef FLASHDUCK_WOODEN_DOG
    if (!direct_app_ai_active() || s_cc_exclusive || s_conn != DUCK_CONN_NONE ||
        s_reject_conn != DUCK_CONN_NONE || ble_gap_adv_active()) {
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
#endif
}

static void disconnect_peer(uint16_t handle)
{
    const int rc = ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    if (rc != 0 && rc != BLE_HS_ENOTCONN && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "Disconnect failed: %d", rc);
    }
}

/* A central that connects but never completes pairing must not occupy the
 * only connection beyond its physical enrollment window. Runs on the host. */
static bool arm_attempt_timeout(void)
{
    const int64_t left_us = s_attempt_until_us - esp_timer_get_time();
    if (left_us <= 0) return false;
    const uint32_t ms = (uint32_t)((left_us + 999) / 1000);
    return ble_npl_callout_reset(&s_attempt_timeout, ble_npl_time_ms_to_ticks32(ms) + 1) == 0;
}

static void attempt_timeout(struct ble_npl_event *event)
{
    (void)event;
    if (s_conn != DUCK_CONN_NONE && s_attempt_until_us &&
        (!pairing_attempt(NULL) || !arm_attempt_timeout())) disconnect_peer(s_conn);
}

static void encryption_changed(uint16_t conn, int status)
{
    if (conn != s_conn || !direct_app_ai_active()) {
        disconnect_peer(conn);
        return;
    }
    s_control_secure = false;
    struct ble_gap_conn_desc desc;
    const bool secure = status == 0 && ble_gap_conn_find(conn, &desc) == 0 &&
                        !cc_identity_matches(&desc.peer_id_addr) && link_is_secure(&desc) && keys_are_secure(&desc.peer_id_addr);
    if (!s_attempt_until_us) {
        if (secure && app_allows(&desc.peer_id_addr)) {
            s_control_secure = true;
        } else {
            disconnect_peer(conn);
        }
        return;
    }
    if (!pairing_attempt(NULL) || !secure || !s_passkey_injected || s_store_failed ||
        s_key_writes != DUCK_BOND_BOTH || !same_identity(&s_written_addr, &desc.peer_id_addr)) {
        /* A wrong passcode may retry within the app's window; a partial
         * NVS write may not (do not ever reuse a half-persisted bond). */
        if (s_store_failed || s_key_writes != 0) {
            close_pairing();
            ESP_LOGW(TAG, "Pairing bond not confirmed");
        }
        disconnect_peer(conn);
        return;
    }

    uint8_t id[7];
    peer_id(&desc.peer_id_addr, id);
    close_pairing();
    if (!save_peer(id)) ESP_LOGW(TAG, "Remote peer was not committed");
    disconnect_peer(conn);
}

static void scan_finish(direct_ble_search_state_t state)
{
    taskENTER_CRITICAL(&s_start_lock);
    s_search_state = state;
    s_search_result_until_us = esp_timer_get_time() + SEARCH_RESULT_US;
    taskEXIT_CRITICAL(&s_start_lock);
}

static void cc_set_state(direct_ble_search_state_t state, cc_phase_t phase, int64_t hold_us)
{
    taskENTER_CRITICAL(&s_start_lock);
    s_search_state = state;
    s_cc_phase = phase;
    if (phase == CC_CONNECT) s_cc_link_view = DIRECT_BLE_REMOTE_CONNECTING;
    s_search_result_until_us = hold_us ? esp_timer_get_time() + hold_us : 0;
    taskEXIT_CRITICAL(&s_start_lock);
}

static void cc_set_exclusive(bool active)
{
    taskENTER_CRITICAL(&s_start_lock);
    s_cc_exclusive = active;
    if (!active) s_cc_resuming = false;
    taskEXIT_CRITICAL(&s_start_lock);
}

static void cc_arm_retry(unsigned ms)
{
    if (s_ready && direct_app_ai_active() && s_cc_has_identity && s_cc_storage_ok &&
        ble_npl_callout_reset(&s_cc_retry, ble_npl_time_ms_to_ticks32(ms)) != 0) {
        ESP_LOGW(TAG, "Chromecast reconnect timer failed");
    }
}

static void cc_backoff(void)
{
    cc_arm_retry(s_cc_retry_ms);
    if (s_cc_retry_ms < CC_RECONNECT_MAX_MS) {
        s_cc_retry_ms *= 2;
        if (s_cc_retry_ms > CC_RECONNECT_MAX_MS) s_cc_retry_ms = CC_RECONNECT_MAX_MS;
    }
}

static void cc_dispatch_manual(void)
{
    taskENTER_CRITICAL(&s_start_lock);
    const bool pending = s_search_state == DIRECT_BLE_SEARCHING;
    taskEXIT_CRITICAL(&s_start_lock);
    if (pending) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_search_event);
}

static void cc_restore_policy(void)
{
    if (s_cc_relaxed) {
        ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
        ble_hs_cfg.sm_mitm = 1;
        ble_hs_cfg.sm_sec_lvl = CONFIG_BT_NIMBLE_SM_LVL;
        s_cc_relaxed = false;
    }
    cc_smp_trace_flush();
}

static void cc_clear_partial_bond(void)
{
    if (s_cc_key_writes != 0) {
        /* Delete only records this attempt added to a previously unused ID. */
        const struct ble_store_key_sec key = { .peer_addr = s_cc_written_addr };
        int our = (s_cc_key_writes & DUCK_BOND_OUR) ? ble_store_delete_our_sec(&key) : 0;
        int peer = (s_cc_key_writes & DUCK_BOND_PEER) ? ble_store_delete_peer_sec(&key) : 0;
        if ((our != 0 && our != BLE_HS_ENOENT) || (peer != 0 && peer != BLE_HS_ENOENT)) {
            s_cc_storage_ok = false;
            ESP_LOGW(TAG, "Chromecast partial bond cleanup failed");
        }
    }
    s_cc_key_writes = 0;
    s_cc_pending_mask = 0;
    memset(s_cc_pending, 0, sizeof(s_cc_pending));
    s_cc_store_failed = false;
    s_cc_security_confirmed = false;
}

static void cc_link_down(void)
{
    taskENTER_CRITICAL(&s_start_lock);
    s_cc_link_view = DIRECT_BLE_REMOTE_OFFLINE;
    taskEXIT_CRITICAL(&s_start_lock);
}

static void cc_release(void)
{
    cc_link_down();
    direct_cc_input_reset();
    ble_npl_callout_stop(&s_cc_timeout);
    cc_restore_policy();
    cc_clear_partial_bond();
    s_cc_conn = DUCK_CONN_NONE;
    s_cc_phase = CC_IDLE;
    cc_set_exclusive(false);
}

static void cc_fail(direct_ble_search_state_t state)
{
    if (s_cc_phase == CC_LINKED) direct_cc_input_reset();
    cc_restore_policy();
    ble_npl_callout_stop(&s_cc_timeout);
    if (s_cc_conn == DUCK_CONN_NONE) {
        if (!s_cc_resuming) scan_finish(state);
        cc_release();
        advertise();
        cc_dispatch_manual();
        cc_backoff();
    } else {
        cc_link_down();
        if (s_cc_resuming) s_cc_phase = CC_CLOSING;
        else cc_set_state(state, CC_CLOSING, SEARCH_RESULT_US);
        disconnect_peer(s_cc_conn);
    }
}

static void cc_timeout(struct ble_npl_event *event)
{
    (void)event;
    if (s_cc_phase == CC_RESTART) {
        ESP_LOGW(TAG, "Chromecast previous link did not close in time");
        cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
    } else if (s_cc_phase == CC_RESUME_ENC || s_cc_phase == CC_RESUME_HID) {
        ESP_LOGW(TAG, "Chromecast stored-bond setup timed out");
        cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
    } else if (s_cc_phase == CC_VERIFY || s_cc_phase == CC_PAIR) {
        ESP_LOGW(TAG, "Chromecast setup timed out");
        cc_fail(s_cc_phase == CC_PAIR ? DIRECT_BLE_SEARCH_PAIR_ERROR : DIRECT_BLE_SEARCH_CONNECT_ERROR);
    }
}

static void cc_encryption_changed(uint16_t handle, int status);

static bool cc_trusted_desc(const struct ble_gap_conn_desc *desc)
{
    return direct_app_ai_active() && desc->role == BLE_GAP_ROLE_MASTER &&
           desc->sec_state.encrypted && desc->sec_state.bonded && desc->sec_state.key_size == DUCK_LTK_BYTES &&
           cc_identity_matches(&desc->peer_id_addr) && !app_allows(&desc->peer_id_addr);
}

static bool cc_input_trusted(uint16_t handle)
{
    struct ble_gap_conn_desc desc;
    return handle == s_cc_conn && s_cc_phase == CC_LINKED &&
           ble_gap_conn_find(handle, &desc) == 0 && cc_trusted_desc(&desc);
}

static void cc_link_ready(uint16_t handle)
{
    ble_npl_callout_stop(&s_cc_timeout);
    s_cc_retry_ms = CC_RECONNECT_MIN_MS;
    taskENTER_CRITICAL(&s_start_lock);
    const bool manual_pending = s_cc_resuming && s_search_state == DIRECT_BLE_SEARCHING;
    s_cc_phase = CC_LINKED;
    s_cc_link_view = DIRECT_BLE_REMOTE_CONNECTED;
    s_cc_exclusive = s_cc_resuming = false;
    if (!manual_pending) {
        s_search_state = DIRECT_BLE_SEARCH_IDLE;
        s_search_result_until_us = 0;
    }
    taskEXIT_CRITICAL(&s_start_lock);
    advertise();
    if (!s_cc_hid_ambiguous) direct_cc_input_start(handle, s_cc_hid_start, s_cc_hid_end, cc_input_trusted);
    if (manual_pending) cc_dispatch_manual();
}

static int cc_hid_discovered(uint16_t handle, const struct ble_gatt_error *error,
                             const struct ble_gatt_svc *service, void *arg)
{
    (void)arg;
    const bool resume = s_cc_phase == CC_RESUME_HID;
    if (handle != s_cc_conn || (!resume && s_cc_phase != CC_VERIFY) || error->status == BLE_HS_ENOTCONN) {
        return BLE_HS_EDONE;
    }
    if (error->status == 0 && service != NULL) {
        if (ble_uuid_cmp(&service->uuid.u, &s_cc_hid.u) == 0) {
            if (s_cc_hid_seen) s_cc_hid_ambiguous = true;
            else {
                s_cc_hid_start = service->start_handle;
                s_cc_hid_end = service->end_handle;
                s_cc_hid_seen = true;
            }
        }
        return 0;
    }
    struct ble_gap_conn_desc desc;
    if (error->status != BLE_HS_EDONE || !s_cc_hid_seen || !direct_app_ai_active() ||
        ble_gap_conn_find(handle, &desc) != 0 || desc.role != BLE_GAP_ROLE_MASTER) {
        ESP_LOGW(TAG, "Chromecast HID discovery failed: %d", error->status);
        cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        return BLE_HS_EDONE;
    }

    if (resume) {
        if (!cc_trusted_desc(&desc) || s_cc_store_failed || s_cc_hid_ambiguous ||
            !s_cc_hid_start || s_cc_hid_end < s_cc_hid_start) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        } else {
            ESP_LOGI(TAG, "Chromecast HID link restored using saved bond");
            cc_link_ready(handle);
        }
        return BLE_HS_EDONE;
    }

    const ble_addr_t *addr = &desc.peer_id_addr;
    const bool allowed = s_reject_conn == DUCK_CONN_NONE && cc_address_unused(addr);
    if (!allowed) {
        ESP_LOGW(TAG, "Chromecast HID verified but peer identity not eligible for bonding");
        cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        return BLE_HS_EDONE;
    }
    cc_set_state(DIRECT_BLE_SEARCH_PAIRING, CC_PAIR, 0);
    /* SMP starts once, on connect. Its successful event follows key staging. */
    if (s_cc_security_confirmed) cc_encryption_changed(handle, 0);
    return BLE_HS_EDONE;
}

static void cc_encryption_changed(uint16_t handle, int status)
{
    if (handle != s_cc_conn) return;
    /* NimBLE reports ENOTCONN from SMP before sending GAP DISCONNECT.
     * Let DISCONNECT report the actual HCI reason instead of closing twice. */
    if (status == BLE_HS_ENOTCONN) return;
    if (s_cc_phase == CC_LINKED) {
        if (status != 0 || !cc_input_trusted(handle)) cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        return;
    }
    if (s_cc_phase == CC_RESUME_ENC || s_cc_phase == CC_RESUME_HID) {
        struct ble_gap_conn_desc desc;
        if (status != 0 || s_cc_store_failed || ble_gap_conn_find(handle, &desc) != 0 ||
            !cc_trusted_desc(&desc)) {
            ESP_LOGW(TAG, "Chromecast saved bond could not restore encryption: %d", status);
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        } else if (s_cc_phase == CC_RESUME_ENC) {
            s_cc_phase = CC_RESUME_HID;
            if (ble_gattc_disc_svc_by_uuid(handle, &s_cc_hid.u, cc_hid_discovered, NULL) != 0) {
                cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            }
        }
        return;
    }
    if (s_cc_phase != CC_VERIFY && s_cc_phase != CC_PAIR) return;
    if (s_cc_phase == CC_VERIFY) {
        if (status == 0) s_cc_security_confirmed = true;
        else {
            ESP_LOGW(TAG, "Chromecast security failed during HID discovery: %d", status);
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        }
        return;
    }
    struct ble_gap_conn_desc desc;
    bool secure = status == 0 && direct_app_ai_active() && !s_cc_store_failed &&
                  s_conn == DUCK_CONN_NONE && s_reject_conn == DUCK_CONN_NONE &&
                  ble_gap_conn_find(handle, &desc) == 0 && desc.role == BLE_GAP_ROLE_MASTER &&
                  desc.sec_state.encrypted && desc.sec_state.bonded &&
                  desc.sec_state.key_size == DUCK_LTK_BYTES;
    if (secure) {
        const ble_addr_t *addr = &desc.peer_id_addr;
        secure = cc_commit_keys(addr);
    }
    const bool used_sc = s_cc_pending[0].sec.sc;
    if (!secure) {
        ESP_LOGW(TAG, "Chromecast bond not confirmed: status=%d pending=%u rejected=%d",
                 status, s_cc_pending_mask, s_cc_store_failed);
        cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        return;
    }
    s_cc_key_writes = 0; /* Committed; clear only the staging buffer. */
    cc_clear_partial_bond();
    cc_restore_policy();
    if (!used_sc) ESP_LOGW(TAG, "Chromecast HID link bonded using Legacy Just Works");
    else ESP_LOGI(TAG, "Chromecast HID link encrypted and bonded using Secure Connections");
    cc_link_ready(handle);
}

static void cc_resume_link(uint16_t handle, const struct ble_gap_conn_desc *desc)
{
    struct ble_store_value_sec peer;
    if (!cc_identity_matches(&desc->peer_id_addr) || s_conn != DUCK_CONN_NONE ||
        s_reject_conn != DUCK_CONN_NONE || !cc_read_keys(&desc->peer_id_addr, &peer)) {
        cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        return;
    }
    s_cc_phase = CC_RESUME_ENC;
    if (ble_npl_callout_reset(&s_cc_timeout, ble_npl_time_ms_to_ticks32(CC_RECONNECT_SETUP_MS)) != 0) {
        mbedtls_platform_zeroize(&peer, sizeof peer);
        cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        return;
    }
    /* Use the responder's LTK and its EDIV/Rand (nonzero for Legacy).
     * security_initiate() is not suitable: it can start a new pairing. */
    const int rc = ble_gap_encryption_initiate(handle, peer.key_size, peer.ltk, peer.ediv,
                                              peer.rand_num, peer.authenticated);
    mbedtls_platform_zeroize(&peer, sizeof peer);
    if (rc != 0) {
        ESP_LOGW(TAG, "Chromecast saved-bond encryption could not start: %d", rc);
        cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
    }
}

static bool cc_restart_after_disconnect(void)
{
    if (s_cc_phase != CC_RESTART) return false;
    /* Keep peripheral admission closed until the new scan starts. */
    ble_npl_callout_stop(&s_cc_timeout);
    s_cc_conn = DUCK_CONN_NONE;
    s_cc_phase = CC_IDLE;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_search_event);
    return true;
}

static int cc_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT: {
        const uint16_t handle = event->connect.conn_handle;
        if (s_cc_phase != CC_CONNECT) {
            if (event->connect.status == 0) disconnect_peer(handle);
            break;
        }
        if (event->connect.status != 0) {
            ESP_LOGW(TAG, "Chromecast connect failed: %d", event->connect.status);
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            break;
        }
        s_cc_conn = handle;
        struct ble_gap_conn_desc desc;
        if (!direct_app_ai_active() || ble_gap_conn_find(handle, &desc) != 0 ||
            desc.role != BLE_GAP_ROLE_MASTER || app_allows(&desc.peer_id_addr)) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            break;
        }
        s_cc_hid_seen = s_cc_hid_ambiguous = false;
        s_cc_hid_start = s_cc_hid_end = 0;
        if (s_cc_resuming) {
            cc_resume_link(handle, &desc);
            break;
        }
        if (!same_identity(&s_cc_target, &desc.peer_ota_addr) &&
            !same_identity(&s_cc_target, &desc.peer_id_addr)) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            break;
        }
        if (s_conn != DUCK_CONN_NONE || s_reject_conn != DUCK_CONN_NONE ||
            !cc_address_unused(&desc.peer_id_addr)) {
            ESP_LOGW(TAG, "Chromecast link not eligible: inbound=%d rejecting=%d or unowned stored keys",
                     s_conn != DUCK_CONN_NONE, s_reject_conn != DUCK_CONN_NONE);
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
            break;
        }
        s_cc_phase = CC_VERIFY;
        /* HID devices can send a Security Request immediately. Set IO
         * policy on the isolated outbound link; keys stay in RAM until
         * both HID discovery and security complete. */
        ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
        ble_hs_cfg.sm_mitm = 0;
        ble_hs_cfg.sm_sec_lvl = 0;
        s_cc_relaxed = true;
        if (ble_npl_callout_reset(&s_cc_timeout, ble_npl_time_ms_to_ticks32(CC_SETUP_MS)) != 0) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            break;
        }
        /* Chromecast Remote can terminate an unencrypted GATT discovery.
         * Start SMP immediately; key writes remain staged until HID verifies. */
        const int sec = ble_gap_security_initiate(handle);
        if (sec != 0 && sec != BLE_HS_EALREADY) {
            ESP_LOGW(TAG, "Chromecast security start failed: %d", sec);
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
            break;
        }
        if (ble_gattc_disc_svc_by_uuid(handle, &s_cc_hid.u, cc_hid_discovered, NULL) != 0) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        }
        break;
    }
    case BLE_GAP_EVENT_ENC_CHANGE:
        cc_encryption_changed(event->enc_change.conn_handle, event->enc_change.status);
        break;
    case BLE_GAP_EVENT_PARING_COMPLETE:
        if (event->pairing_complete.conn_handle == s_cc_conn && event->pairing_complete.status != 0) {
            ESP_LOGW(TAG, "Chromecast SMP pairing failed: %d", event->pairing_complete.status);
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.conn_handle == s_cc_conn) {
            ESP_LOGW(TAG, "Chromecast requested unexpected passkey action: %d", event->passkey.params.action);
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        if (event->repeat_pairing.conn_handle == s_cc_conn) {
            ESP_LOGW(TAG, "Chromecast requested repeat pairing; existing bond retained");
            cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        }
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_NOTIFY_RX:
        direct_cc_input_receive(event->notify_rx.conn_handle, event->notify_rx.attr_handle,
                                event->notify_rx.indication, event->notify_rx.om);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle == s_cc_conn) {
            const cc_phase_t phase = s_cc_phase;
            if (cc_restart_after_disconnect()) break;
            if (phase == CC_LINKED) {
                ESP_LOGI(TAG, "Chromecast disconnected: reason=%d", event->disconnect.reason);
            } else if (phase != CC_CLOSING) {
                ESP_LOGW(TAG, "Chromecast disconnected during setup: phase=%d reason=%d",
                         phase, event->disconnect.reason);
                if (!s_cc_resuming) {
                    scan_finish(phase == CC_PAIR ? DIRECT_BLE_SEARCH_PAIR_ERROR : DIRECT_BLE_SEARCH_CONNECT_ERROR);
                }
            }
            if (phase == CC_LINKED) s_cc_retry_ms = CC_RECONNECT_MIN_MS;
            cc_release();
            advertise();
            cc_dispatch_manual();
            cc_backoff();
        }
        break;
    default:
        break;
    }
    return 0;
}

static bool cc_connectable(const struct ble_gap_disc_desc *report)
{
    for (unsigned i = 0; i < s_cc_adv_count; ++i) {
        if (same_identity(&report->addr, &s_cc_adv[i])) {
            return report->event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                   report->event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP;
        }
    }
    if (report->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND) return false;
    s_cc_adv[s_cc_adv_next] = report->addr;
    s_cc_adv_next = (s_cc_adv_next + 1) % CC_ADV_CACHE;
    if (s_cc_adv_count < CC_ADV_CACHE) ++s_cc_adv_count;
    return true;
}

static int scan_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (s_cc_phase != CC_SCAN) return 0;
    if (event->type == BLE_GAP_EVENT_DISC && direct_app_ai_active()) {
        struct ble_gap_disc_desc *report = &event->disc;
        ble_addr_t id = report->addr;
        if (id.type == BLE_ADDR_PUBLIC_ID || id.type == BLE_ADDR_RANDOM_ID) id.type -= 2;
        if (app_allows(&id) || !cc_connectable(report) ||
            !direct_chromecast_adv_matches(report->data, report->length_data)) return 0;

        /* Cancel before initiating. A successful cancel does not emit DISC_COMPLETE. */
        const int cancel = ble_gap_disc_cancel();
        if (cancel != 0 && cancel != BLE_HS_EALREADY) {
            ESP_LOGW(TAG, "Chromecast scan cancel failed: %d", cancel);
            return 0;
        }
        s_cc_target = id;
        cc_set_state(DIRECT_BLE_SEARCH_CONNECTING, CC_CONNECT, 0);
        const int rc = ble_gap_connect(s_own_addr_type, &s_cc_target, CC_CONNECT_MS, NULL, cc_gap_event, NULL);
        if (rc != 0) {
            ESP_LOGW(TAG, "Chromecast connect start failed: %d", rc);
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        } else {
            ESP_LOGI(TAG, "Connecting to Chromecast candidate (RSSI %d)", report->rssi);
        }
    } else if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        cc_fail(event->disc_complete.reason == 0 ? DIRECT_BLE_SEARCH_NOT_FOUND : DIRECT_BLE_SEARCH_ERROR);
    }
    return 0;
}

static void cc_reconnect_on_host(struct ble_npl_event *event)
{
    (void)event;
    if (!s_ready || !direct_app_ai_active() || s_cc_phase != CC_IDLE || !s_cc_storage_ok || !s_cc_has_identity) return;
    if (!cc_read_keys(&s_cc_bond, NULL)) {
        ESP_LOGW(TAG, "Chromecast saved bond unavailable; use explicit pairing to recover");
        return;
    }

    taskENTER_CRITICAL(&s_start_lock);
    const bool available = !s_cc_exclusive && s_search_state != DIRECT_BLE_SEARCHING &&
                           s_conn == DUCK_CONN_NONE && s_reject_conn == DUCK_CONN_NONE &&
                           s_until_us <= esp_timer_get_time();
    if (available) {
        s_cc_exclusive = s_cc_resuming = true;
        s_cc_link_view = DIRECT_BLE_REMOTE_CONNECTING;
    }
    taskEXIT_CRITICAL(&s_start_lock);
    if (!available) {
        /* Let an existing controller or enrollment window finish undisturbed. */
        cc_arm_retry(CC_RECONNECT_MIN_MS);
        return;
    }
    if (ble_gap_adv_active()) {
        const int rc = ble_gap_adv_stop();
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            cc_fail(DIRECT_BLE_SEARCH_BUSY);
            return;
        }
    }
    /* Initiate only to the owned identity. Normal reconnect advertisements
     * can be directed and need not contain a name or HID UUID. */
    s_cc_phase = CC_CONNECT;
    const int rc = ble_gap_connect(s_own_addr_type, &s_cc_bond, CC_RECONNECT_CONNECT_MS, NULL, cc_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "Chromecast reconnect could not start: %d", rc);
        cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
    }
}

static void scan_start_on_host(struct ble_npl_event *event)
{
    (void)event;
    taskENTER_CRITICAL(&s_start_lock);
    const bool start = s_ready && s_search_state == DIRECT_BLE_SEARCHING;
    const bool wait_for_resume = s_cc_resuming;
    const bool available = s_conn == DUCK_CONN_NONE && s_reject_conn == DUCK_CONN_NONE &&
                           s_until_us <= esp_timer_get_time();
    /* Lock out a new physical enrollment in the same critical section that
     * admits this candidate. A pre-existing enrollment is not canceled. */
    const bool restart = s_cc_phase == CC_LINKED;
    const bool admitted = start && available && (restart || s_cc_phase == CC_IDLE);
    if (admitted) s_cc_exclusive = true;
    taskEXIT_CRITICAL(&s_start_lock);
    if (!start || wait_for_resume) return;
    if (!admitted) {
        if (s_cc_phase == CC_IDLE) cc_set_exclusive(false);
        scan_finish(DIRECT_BLE_SEARCH_BUSY);
        return;
    }
    ble_npl_callout_stop(&s_cc_retry);
    if (!direct_app_ai_active() || !s_cc_storage_ok) {
        cc_fail(s_cc_storage_ok ? DIRECT_BLE_SEARCH_ERROR : DIRECT_BLE_SEARCH_PAIR_ERROR);
        return;
    }
    if (ble_gap_adv_active()) {
        const int rc = ble_gap_adv_stop();
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            cc_fail(DIRECT_BLE_SEARCH_BUSY);
            return;
        }
    }
    if (restart) {
        s_cc_phase = CC_RESTART;
        cc_link_down();
        direct_cc_input_reset();
        if (ble_npl_callout_reset(&s_cc_timeout, ble_npl_time_ms_to_ticks32(CC_CONNECT_MS)) != 0) {
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
            return;
        }
        const int rc = ble_gap_terminate(s_cc_conn, BLE_ERR_REM_USER_CONN_TERM);
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            ESP_LOGW(TAG, "Chromecast previous link disconnect failed: %d", rc);
            cc_fail(DIRECT_BLE_SEARCH_CONNECT_ERROR);
        }
        return;
    }
    if (!cc_forget_keys()) {
        cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
        return;
    }
    s_cc_adv_count = s_cc_adv_next = 0;
    s_cc_phase = CC_SCAN;
    /* Active discovery also receives the device name from scan responses. */
    const struct ble_gap_disc_params params = { .itvl = 160, .window = 48 };
    const int rc = ble_gap_disc(s_own_addr_type, DIRECT_BLE_CHROMECAST_SCAN_S * 1000, &params, scan_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "Chromecast scan start failed: %d", rc);
        cc_fail(DIRECT_BLE_SEARCH_ERROR);
    }
}

static void reset_connection_state(void)
{
    ble_npl_callout_stop(&s_attempt_timeout);
    s_conn = DUCK_CONN_NONE;
    s_attempt_until_us = 0;
    s_control_secure = false;
    s_passkey_injected = false;
    s_store_failed = false;
    s_key_writes = 0;
    direct_app_remote_control_lost();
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
        int64_t until = 0;
        if (!direct_app_ai_active() || s_cc_exclusive || s_conn != DUCK_CONN_NONE ||
            s_reject_conn != DUCK_CONN_NONE || ble_gap_conn_find(handle, &desc) != 0 || desc.role != BLE_GAP_ROLE_SLAVE ||
            cc_identity_matches(&desc.peer_id_addr) ||
            (s_has_peer ? (!app_allows(&desc.peer_id_addr) || !keys_are_secure(&desc.peer_id_addr))
                        : !window_snapshot(&until, NULL))) {
            s_reject_conn = handle;
            /* A connection already in flight may beat the advertising stop.
             * It is not eligible for control; restore policy immediately. */
            if (s_cc_relaxed) cc_fail(DIRECT_BLE_SEARCH_PAIR_ERROR);
            disconnect_peer(handle);
            break;
        }
        s_conn = handle;
        s_attempt_until_us = until;
        if (until && !arm_attempt_timeout()) {
            disconnect_peer(handle);
            break;
        }
        const int rc = ble_gap_security_initiate(handle);
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            disconnect_peer(handle);
        }
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle == s_conn) {
            reset_connection_state();
        } else if (event->disconnect.conn.conn_handle == s_reject_conn) {
            s_reject_conn = DUCK_CONN_NONE;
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
        /* AP recovery does not reset this bond. Never weaken or replace
         * the established pairing on a repeat request. */
        disconnect_peer(event->repeat_pairing.conn_handle);
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        const uint16_t handle = event->passkey.conn_handle;
        const uint8_t action = event->passkey.params.action;
        uint32_t passkey;
        if (handle != s_conn || s_passkey_injected || action != BLE_SM_IOACT_DISP ||
            !pairing_attempt(&passkey)) {
            disconnect_peer(handle);
            break;
        }
        struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = passkey };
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
    if (s_store_failed || s_key_writes != 0) close_pairing();
    taskENTER_CRITICAL(&s_start_lock);
    s_ready = false;
    s_until_us = 0;
    s_passkey = 0;
    taskEXIT_CRITICAL(&s_start_lock);
    ble_npl_callout_stop(&s_cc_retry);
    scan_finish(DIRECT_BLE_SEARCH_ERROR);
    cc_release();
    reset_connection_state();
    s_reject_conn = DUCK_CONN_NONE;
    ESP_LOGW(TAG, "Host reset: %d", reason);
}

static void host_sync(void)
{
    if (!s_store_write || ble_hs_cfg.store_write_cb != record_store_write || ble_hs_cfg.store_status_cb) {
        ESP_LOGE(TAG, "NimBLE bond-store guard missing after host sync; BLE disabled");
        return;
    }
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "No usable local BLE identity: %d", rc);
        return;
    }
    taskENTER_CRITICAL(&s_start_lock);
    s_ready = true;
    taskEXIT_CRITICAL(&s_start_lock);
    advertise();
    s_cc_retry_ms = CC_RECONNECT_MIN_MS;
    cc_arm_retry(CC_RECONNECT_FIRST_MS);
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
    esp_err_t err = load_peer();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Remote identity unreadable; BLE disabled: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    s_cc_storage_ok = cc_load_bond();
    if (!s_cc_storage_ok) ESP_LOGW(TAG, "Chromecast identity unreadable; central disabled");
    taskENTER_CRITICAL(&s_start_lock);
    s_pair_allowed = !s_has_peer;
    taskEXIT_CRITICAL(&s_start_lock);
    err = nimble_port_init();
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
    /* In ESP-IDF 6.0.1 this rejects non-SC Pairing Requests (peripheral)
     * and short keys in either role; the central's Pairing Response checks
     * Legacy compile support separately. Never clear this runtime flag. */
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_sec_lvl = CONFIG_BT_NIMBLE_SM_LVL;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_npl_callout_init(&s_attempt_timeout, nimble_port_get_dflt_eventq(), attempt_timeout, NULL);
    ble_npl_event_init(&s_search_event, scan_start_on_host, NULL);
    ble_npl_callout_init(&s_cc_timeout, nimble_port_get_dflt_eventq(), cc_timeout, NULL);
    ble_npl_callout_init(&s_cc_retry, nimble_port_get_dflt_eventq(), cc_reconnect_on_host, NULL);
    direct_cc_input_init();
    ble_svc_gap_init();
#ifdef FLASHDUCK_WOODEN_DOG
    const int rc = ble_svc_gap_device_name_set("WoodenDog");
#else
    int rc = ble_svc_gap_device_name_set(DIRECT_BLE_NAME);
    if (rc == 0) {
        rc = ble_gatts_count_cfg(s_services);
    }
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_services);
    }
#endif
    if (rc == 0 && s_store_write != NULL) {
        nimble_port_freertos_init(host_task);
    } else {
        ESP_LOGE(TAG, "GATT or bond-store initialization failed: %d", rc);
        (void)nimble_port_deinit();
    }
    vTaskDelete(NULL);
}

esp_err_t direct_ble_connect_chromecast(void)
{
    if (!direct_app_ai_active()) return ESP_ERR_INVALID_STATE;
    taskENTER_CRITICAL(&s_start_lock);
    const bool ready = s_ready;
    const bool allowed = (!s_cc_exclusive || s_cc_resuming) && s_search_state != DIRECT_BLE_SEARCHING;
    if (allowed) {
        s_search_state = ready ? DIRECT_BLE_SEARCHING : DIRECT_BLE_SEARCH_ERROR;
        s_search_result_until_us = ready ? 0 : esp_timer_get_time() + SEARCH_RESULT_US;
    }
    taskEXIT_CRITICAL(&s_start_lock);
    if (!allowed || !ready) return ESP_ERR_INVALID_STATE;

    /* All GAP and GATT calls remain on the NimBLE host event task. */
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_search_event);
    return ESP_OK;
}

direct_ble_search_state_t direct_ble_chromecast_search_view(direct_ble_remote_link_t *link)
{
    taskENTER_CRITICAL(&s_start_lock);
    if (link) *link = s_cc_link_view;
    const direct_ble_search_state_t state = s_search_result_until_us &&
        esp_timer_get_time() >= s_search_result_until_us ? DIRECT_BLE_SEARCH_IDLE : s_search_state;
    taskEXIT_CRITICAL(&s_start_lock);
    return state;
}

esp_err_t direct_ble_start(void)
{
    if (!direct_app_ai_active()) return ESP_ERR_INVALID_STATE;
    taskENTER_CRITICAL(&s_start_lock);
    const bool start = !s_start_requested;
    s_start_requested = true;
    taskEXIT_CRITICAL(&s_start_lock);
    if (!start) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xTaskCreate(start_task, "duck_ble_init", 4096, NULL,
                    tskIDLE_PRIORITY + 2, NULL) != pdPASS) {
        taskENTER_CRITICAL(&s_start_lock);
        s_start_requested = false;
        taskEXIT_CRITICAL(&s_start_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
