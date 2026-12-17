#!/usr/bin/env python3
"""Exercise the production HID/SMP callbacks with a simulated host and key store."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
Fakes = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "direct_ble.h"
#include "direct_chromecast_input.h"

#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define cc_smp_trace_flush() ((void)0)
#define DUCK_CONN_NONE UINT16_MAX
#define DUCK_LTK_BYTES 16
#define DUCK_BOND_OUR 1u
#define DUCK_BOND_PEER 2u
#define DUCK_BOND_BOTH 3u
#define SEARCH_RESULT_US 10000000
#define CONFIG_BT_NIMBLE_SM_LVL 3
#define ESP_LOGE(...) ((void)0)
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 0x103
#define CC_RECONNECT_FIRST_MS 1000u
#define CC_RECONNECT_MIN_MS 4000u
#define CC_RECONNECT_MAX_MS 60000u
#define CC_RECONNECT_CONNECT_MS 5000
#define CC_RECONNECT_SETUP_MS 5000
#define taskENTER_CRITICAL(lock) ((void)0)
#define taskEXIT_CRITICAL(lock) ((void)0)
#define MYNEWT_VAL(name) MYNEWT_VAL_##name
#define MYNEWT_VAL_BLE_HS_PVCY 1
#define MYNEWT_VAL_BLE_HOST_BASED_PRIVACY 0
#define BLE_HS_HCI_ERR(e) (0x200 + (e))
enum { BLE_ERR_UNK_CONN_ID=2 };
enum { BLE_HS_ENOENT=1, BLE_HS_EAUTHEN, BLE_HS_EDONE, BLE_HS_EALREADY, BLE_HS_EAGAIN, BLE_HS_ENOTCONN, BLE_GAP_ROLE_MASTER };
enum { BLE_STORE_OBJ_TYPE_OUR_SEC=1, BLE_STORE_OBJ_TYPE_PEER_SEC, BLE_STORE_OBJ_TYPE_PEER_ADDR };
enum { BLE_SM_IO_CAP_DISP_ONLY=0, BLE_SM_IO_CAP_NO_IO=3 };
typedef enum { CC_IDLE, CC_SCAN, CC_CONNECT, CC_VERIFY, CC_PAIR, CC_RESUME_ENC, CC_RESUME_HID,
               CC_LINKED, CC_RESTART, CC_CLOSING } cc_phase_t;
typedef int esp_err_t;
enum { BLE_ERR_REM_USER_CONN_TERM=0x13, CC_CONNECT_MS=5000, CC_SETUP_MS=15000 };
enum { BLE_GAP_EVENT_CONNECT, BLE_GAP_EVENT_DISCONNECT, BLE_GAP_EVENT_ENC_CHANGE,
       BLE_GAP_EVENT_PARING_COMPLETE, BLE_GAP_EVENT_PASSKEY_ACTION, BLE_GAP_EVENT_REPEAT_PAIRING,
       BLE_GAP_EVENT_NOTIFY_RX, BLE_GAP_REPEAT_PAIRING_IGNORE };
typedef struct { uint8_t type, val[6]; } ble_addr_t;
struct ble_gap_conn_desc {
    int role;
    ble_addr_t peer_id_addr, peer_ota_addr;
    struct { bool encrypted, bonded; int key_size; } sec_state;
};
struct ble_store_key_sec { ble_addr_t peer_addr; };
struct ble_store_value_sec {
    ble_addr_t peer_addr;
    bool ltk_present, sc;
    int key_size;
    bool authenticated;
    uint8_t ltk[16];
    uint16_t ediv;
    uint64_t rand_num;
};
#define mbedtls_platform_zeroize(p, n) ((void)memset(p, 0, n))
union ble_store_value { struct ble_store_value_sec sec; };
struct ble_gatt_error { int status; };
struct ble_gatt_svc { struct { uint16_t u; } uuid; uint16_t start_handle, end_handle; };
struct os_mbuf { int unused; };
struct ble_npl_event { int unused; };
struct ble_gap_event {
    int type;
    union {
        struct { uint16_t conn_handle; int status; } connect, enc_change, pairing_complete;
        struct { uint16_t conn_handle; struct { int action; } params; } passkey;
        struct { uint16_t conn_handle; } repeat_pairing;
        struct { uint16_t conn_handle, attr_handle; bool indication; struct os_mbuf *om; } notify_rx;
        struct { struct { uint16_t conn_handle; } conn; int reason; } disconnect;
    };
};
struct ble_gap_disc_params { int itvl, window; };
static bool s_ready, advertising;
static int64_t s_until_us;
static uint8_t s_own_addr_type;
static unsigned s_cc_adv_count, s_cc_adv_next, scans, restarts;
static struct ble_npl_event s_search_event;
static int scan_event(struct ble_gap_event *event, void *arg) { (void)event; (void)arg; return 0; }
static struct { uint16_t u; } s_cc_hid = {0x1812};
static struct {
    int sm_io_cap, sm_mitm, sm_sec_lvl;
    int (*store_write_cb)(int, const union ble_store_value *);
    void (*store_status_cb)(void);
} ble_hs_cfg;
static cc_phase_t s_cc_phase;
static direct_ble_search_state_t s_search_state;
static direct_ble_remote_link_t s_cc_link_view;
static int64_t s_search_result_until_us;
static int s_cc_timeout, s_cc_retry;
static unsigned s_cc_retry_ms = CC_RECONNECT_MIN_MS;
static bool s_cc_resuming;
static bool s_cc_has_identity, s_cc_store_failed, s_cc_storage_ok, s_cc_relaxed, s_cc_hid_seen, s_cc_exclusive;
static bool trusted_identity, fail_save, host_locked, s_cc_committing, s_cc_security_confirmed;
static bool s_passkey_injected, s_store_failed;
static unsigned s_key_writes;
static ble_addr_t s_written_addr;
static bool pairing_attempt(void *unused) { (void)unused; return s_passkey_injected; }
static unsigned s_cc_key_writes, s_cc_pending_mask, stored, disconnects, advertised;
static unsigned deletes, privacy_removes, security_requests, hid_requests, encryption_requests, connects;
static int security_start_status, encryption_start_status, connect_start_status;
static unsigned tx_calls, tx_frees;
static int os_mbuf_copydata(const struct os_mbuf *om, int off, int len, void *out) {
    assert(!off && len == 1);
    if (om->unused < 0) return -1;
    *(uint8_t *)out = om->unused;
    return 0;
}
static void os_mbuf_free_chain(struct os_mbuf *om) { assert(om); ++tx_frees; }
int __real_ble_sm_tx(uint16_t h, struct os_mbuf *om) { assert(h && om); ++tx_calls; return 17; }
static int fail_delete, privacy_status;
static const ble_addr_t foreign_peer = {0, {2}};
static bool foreign_bond, skip_peer_delete;
static unsigned fail_write_mask;
static union ble_store_value s_cc_pending[2];
static uint16_t s_cc_conn, s_conn, s_reject_conn, s_cc_hid_start, s_cc_hid_end;
static bool s_cc_hid_ambiguous, ai_active = true;
static bool (*input_trust)(uint16_t);
static unsigned input_starts, input_forwards, input_accepted;
static uint16_t input_event_conn, input_event_attr;
static bool input_event_indication;
static const struct os_mbuf *input_event_payload;
static ble_addr_t s_cc_bond, s_cc_written_addr, s_cc_target;
static struct ble_gap_conn_desc link;
static struct ble_store_value_sec keys[2];
static bool same_identity(const ble_addr_t *a, const ble_addr_t *b) { return memcmp(a,b,sizeof *a) == 0; }
static bool identity_valid(const ble_addr_t *a) { return a->val[0] != 0; }
static bool app_allows(const ble_addr_t *a) { return trusted_identity && same_identity(a, &link.peer_id_addr); }
static bool direct_app_ai_active(void) { return ai_active; }
void direct_cc_input_start(uint16_t conn, uint16_t hid_start, uint16_t hid_end,
                           bool (*trusted)(uint16_t)) {
    assert(!input_trust && conn == s_cc_conn && hid_start == 0x20 && hid_end == 0x28);
    assert(stored == DUCK_BOND_BOTH && s_cc_has_identity && !s_cc_pending_mask && !s_cc_committing);
    assert(same_identity(&link.peer_id_addr, &s_cc_bond));
    assert(same_identity(&keys[0].peer_addr, &s_cc_bond) && same_identity(&keys[1].peer_addr, &s_cc_bond));
    assert(trusted && trusted(conn) && !trusted(conn + 1));
    input_trust = trusted;
    ++input_starts;
}
void direct_cc_input_reset(void) { input_trust = NULL; }
void direct_cc_input_receive(uint16_t conn, uint16_t attr, bool indication,
                             const struct os_mbuf *payload) {
    ++input_forwards;
    input_event_conn = conn;
    input_event_attr = attr;
    input_event_indication = indication;
    input_event_payload = payload;
    /* Mock only the session/guard boundary. Report parsing and subscriptions
     * belong to the input module, not these setup callback tests. */
    if (input_trust && input_trust(conn)) ++input_accepted;
}
static int ble_gap_conn_find(uint16_t handle, struct ble_gap_conn_desc *out) {
    assert(handle == s_cc_conn && !host_locked);
    *out = link;
    return 0;
}
static int fake_read(unsigned i, const struct ble_store_key_sec *k, struct ble_store_value_sec *out) {
    assert(!host_locked);
    if (!(stored & (1u << i)) || !same_identity(&k->peer_addr, &keys[i].peer_addr)) return BLE_HS_ENOENT;
    *out = keys[i];
    return 0;
}
static int fake_delete(unsigned i, const struct ble_store_key_sec *k) {
    struct ble_store_value_sec key;
    if (fake_read(i, k, &key) != 0) return BLE_HS_ENOENT;
    stored &= ~(1u << i);
    return 0;
}
#define ble_store_read_our_sec(k, v) fake_read(0, k, v)
#define ble_store_read_peer_sec(k, v) fake_read(1, k, v)
#define ble_store_delete_our_sec(k) fake_delete(0, k)
#define ble_store_delete_peer_sec(k) fake_delete(1, k)
static int ble_hs_pvcy_remove_entry(uint8_t type, const uint8_t *addr) {
    assert(!host_locked && type == s_cc_bond.type && !memcmp(addr, s_cc_bond.val, 6));
    privacy_removes++;
    return privacy_status;
}
static int ble_store_util_delete_peer(const ble_addr_t *addr) {
    const struct ble_store_key_sec key = { .peer_addr = *addr };
    deletes++;
    if (fail_delete) return fail_delete;
    if (same_identity(addr, &foreign_peer)) foreign_bond = false;
    (void)ble_store_delete_our_sec(&key);
    if (!skip_peer_delete) (void)ble_store_delete_peer_sec(&key);
    return 0;
}
static int raw_store_write(int type, const union ble_store_value *v) {
    unsigned i = type == BLE_STORE_OBJ_TYPE_OUR_SEC ? 0 : 1;
    assert(host_locked);
    keys[i] = v->sec;
    stored |= 1u << i;  /* NimBLE updates RAM even if persistence fails. */
    return fail_write_mask & (1u << i) ? 9 : 0;
}
static int (*s_store_write)(int, const union ble_store_value *);
static unsigned store_initializations;
static void eviction_handler(void) { assert(false); }
static void __real_ble_store_config_init(void) {
    ++store_initializations;
    ble_hs_cfg.store_write_cb = raw_store_write;
    ble_hs_cfg.store_status_cb = eviction_handler;
}
static int fake_write(int type, const union ble_store_value *v) {
    assert(!host_locked);
    host_locked = true;
    const int rc = ble_hs_cfg.store_write_cb(type, v);
    host_locked = false;
    return rc;
}
#define ble_store_write_our_sec(v) fake_write(BLE_STORE_OBJ_TYPE_OUR_SEC, (const union ble_store_value *)(v))
#define ble_store_write_peer_sec(v) fake_write(BLE_STORE_OBJ_TYPE_PEER_SEC, (const union ble_store_value *)(v))
static bool cc_save_bond(const ble_addr_t *a) {
    if (fail_save) return false;
    s_cc_bond = *a;
    s_cc_has_identity = true;
    return true;
}
static void ble_npl_callout_stop(int *t) { *t = 0; }
static int ble_npl_time_ms_to_ticks32(int ms) { return ms; }
static int ble_npl_callout_reset(int *t, int ms) { *t = ms; return 0; }
static void *nimble_port_get_dflt_eventq(void) { return NULL; }
static void ble_npl_eventq_put(void *q, struct ble_npl_event *event) {
    assert(!q && event == &s_search_event);
    restarts++;
}
static bool ble_gap_adv_active(void) { return advertising; }
static int ble_gap_adv_stop(void) { advertising = false; return 0; }
static int ble_gap_disc(uint8_t type, int ms, const struct ble_gap_disc_params *p,
                        int (*cb)(struct ble_gap_event *, void *), void *arg) {
    assert(type == s_own_addr_type && ms > 0 && p->window <= p->itvl && cb == scan_event && !arg);
    assert(s_cc_exclusive && s_cc_conn == DUCK_CONN_NONE && !advertising && !stored);
    scans++;
    return 0;
}
static int64_t esp_timer_get_time(void) { return 1; }
static int ble_hs_util_ensure_addr(int privacy) { assert(!privacy); return 0; }
static int ble_hs_id_infer_auto(int privacy, uint8_t *type) { assert(!privacy); *type = 0; return 0; }
static void advertise(void) { assert(ble_hs_cfg.sm_mitm); advertising = true; advertised++; }
static void disconnect_peer(uint16_t h) { assert(h == s_cc_conn); disconnects++; }
static int ble_gap_terminate(uint16_t h, int reason) {
    assert(reason == BLE_ERR_REM_USER_CONN_TERM);
    disconnect_peer(h);
    return 0;
}
static int ble_uuid_cmp(const uint16_t *a, const uint16_t *b) { return *a != *b; }
static int ble_gap_security_initiate(uint16_t h) {
    assert(h == s_cc_conn && s_cc_phase == CC_VERIFY && s_cc_exclusive);
    assert(ble_hs_cfg.sm_io_cap == BLE_SM_IO_CAP_NO_IO && !ble_hs_cfg.sm_mitm && !ble_hs_cfg.sm_sec_lvl);
    assert(!stored && foreign_bond);
    security_requests++;
    return security_start_status;
}
static int ble_gap_encryption_initiate(uint16_t h, uint8_t size, const uint8_t *ltk,
                                      uint16_t ediv, uint64_t rand_val, int auth) {
    assert(h == s_cc_conn && s_cc_phase == CC_RESUME_ENC && s_cc_exclusive && !s_cc_relaxed);
    assert(ble_hs_cfg.sm_io_cap == BLE_SM_IO_CAP_DISP_ONLY && ble_hs_cfg.sm_mitm &&
           ble_hs_cfg.sm_sec_lvl == CONFIG_BT_NIMBLE_SM_LVL);
    assert(size == keys[1].key_size && !memcmp(ltk, keys[1].ltk, size) && ediv == keys[1].ediv &&
           rand_val == keys[1].rand_num && auth == keys[1].authenticated);
    encryption_requests++;
    return encryption_start_status;
}
static int ble_gap_connect(uint8_t type, const ble_addr_t *addr, int ms, const void *params,
                           int (*cb)(struct ble_gap_event *, void *), void *arg) {
    assert(type == s_own_addr_type && same_identity(addr, &s_cc_bond));
    assert(ms == CC_RECONNECT_CONNECT_MS && !params && cb && !arg);
    assert(s_cc_exclusive && s_cc_resuming && !advertising && stored == DUCK_BOND_BOTH);
    connects++;
    return connect_start_status;
}
static int ble_gattc_disc_svc_by_uuid(uint16_t h, const uint16_t *uuid,
                                     int (*cb)(uint16_t, const struct ble_gatt_error *, const struct ble_gatt_svc *, void *),
                                     void *arg) {
    assert(h == s_cc_conn && *uuid == 0x1812 && cb && !arg);
    assert(s_cc_resuming ? encryption_requests > 0 && link.sec_state.encrypted && !security_requests
                        : security_requests == 1);
    hid_requests++;
    return 0;
}
'''

CASES = r'''
static const struct ble_gatt_svc hid = {.uuid = {0x1812}, .start_handle = 0x20, .end_handle = 0x28};
static const struct ble_gatt_error found = {0}, done = {BLE_HS_EDONE};
static struct os_mbuf notification_payload;

static void notify(uint16_t conn) {
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_NOTIFY_RX,
        .notify_rx = { .conn_handle = conn, .attr_handle = 0x25, .indication = true,
                       .om = &notification_payload },
    };
    cc_gap_event(&event, NULL);
}
static const union ble_store_value ltk = {.sec = {.peer_addr = {0, {1}}, .ltk_present = true, .sc = true, .key_size = 16}};

static void first_connect(void) {
    memset(&link, 0, sizeof link);
    link.peer_id_addr = ltk.sec.peer_addr;
    link.role = BLE_GAP_ROLE_MASTER;
    s_cc_phase = CC_VERIFY;
    s_search_state = DIRECT_BLE_SEARCH_CONNECTING;
    s_cc_hid_seen = s_cc_hid_ambiguous = false;
    s_cc_hid_start = s_cc_hid_end = 0;
    s_cc_has_identity = trusted_identity = fail_save = false;
    fail_write_mask = 0;
    ai_active = true;
    assert(!input_trust);
    input_starts = input_forwards = input_accepted = 0;
    assert(!s_cc_pending_mask && !s_cc_committing && !s_cc_security_confirmed && !host_locked);
    s_conn = s_reject_conn = DUCK_CONN_NONE;
    s_cc_conn = 8;
    s_cc_storage_ok = s_cc_relaxed = s_cc_exclusive = true;
    ble_hs_cfg.sm_mitm = ble_hs_cfg.sm_sec_lvl = 0;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    disconnects = advertised = stored = deletes = privacy_removes = security_requests = hid_requests = 0;
    fail_delete = privacy_status = security_start_status = 0;
    foreign_bond = true;
    skip_peer_delete = false;
}
static void verify_hid(void) {
    cc_hid_discovered(8, &found, &hid, NULL);
    assert(s_cc_phase == CC_VERIFY);
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_cc_phase == CC_PAIR);
}
static void encrypt_link(void) {
    link.sec_state.encrypted = link.sec_state.bonded = true;
    link.sec_state.key_size = 16;
    struct ble_gap_event encrypted = { .type = BLE_GAP_EVENT_ENC_CHANGE,
                                      .enc_change = { .conn_handle = 8, .status = 0 } };
    cc_gap_event(&encrypted, NULL);
}
static int our_key(void) { return ble_store_write_our_sec(&ltk.sec); }
static void stage_keys(void) {
    assert(our_key() == BLE_HS_EAGAIN);
    assert(ble_store_write_peer_sec(&ltk.sec) == BLE_HS_EAGAIN);
    assert(s_cc_pending_mask == DUCK_BOND_BOTH && !stored);
}
static void reconnect_cases(void);
int main(void) {
    /* ESP-IDF calls store init once from the app and again from privacy
     * startup, including when the host resynchronizes. Each must gate writes. */
    for (unsigned i = 1; i <= 3; ++i) {
        __wrap_ble_store_config_init();
        assert(store_initializations == i && s_store_write == raw_store_write);
        assert(ble_hs_cfg.store_write_cb == record_store_write && !ble_hs_cfg.store_status_cb);
        s_conn = DUCK_CONN_NONE;
        assert(our_key() == BLE_HS_EAUTHEN && !stored);
    }
    first_connect();
    verify_hid();
    /* Match ble_sm_process_result in IDF 6.0.1: pairing-complete first,
     * then both writes (their return values do not reach the GAP status),
     * then encryption-change. A successful SMP event alone is insufficient. */
    struct ble_gap_event paired = { .type = BLE_GAP_EVENT_PARING_COMPLETE,
                                    .pairing_complete = { .conn_handle = 8, .status = 0 } };
    cc_gap_event(&paired, NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIRING && !s_cc_pending_mask && !stored && !input_starts);
    stage_keys();
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIRING && !s_cc_has_identity && !input_starts);
    notify(8);
    assert(input_forwards == 1 && !input_accepted);
    encrypt_link();
    assert(s_search_state == DIRECT_BLE_SEARCH_IDLE && s_cc_link_view == DIRECT_BLE_REMOTE_CONNECTED && s_cc_has_identity && stored == 3);
    assert(!disconnects && advertised == 1 && !s_cc_exclusive && ble_hs_cfg.sm_sec_lvl == 3);
    assert(input_starts == 1 && input_trust);
    notify(9);
    assert(input_forwards == 2 && !input_accepted);
    notify(8);
    assert(input_forwards == 3 && input_accepted == 1);
    assert(input_event_conn == 8 && input_event_attr == 0x25 && input_event_indication);
    assert(input_event_payload == &notification_payload);

    /* A reused handle alone cannot authorize a different peer, an inbound
     * control identity, a weaker link, or input outside AI mode. */
    link.peer_id_addr = foreign_peer;
    notify(8);
    link.peer_id_addr = ltk.sec.peer_addr;
    trusted_identity = true;
    notify(8);
    trusted_identity = false;
    link.role = 0;
    notify(8);
    link.role = BLE_GAP_ROLE_MASTER;
    link.sec_state.bonded = false;
    notify(8);
    link.sec_state.bonded = true;
    link.sec_state.key_size = 15;
    notify(8);
    link.sec_state.key_size = 16;
    ai_active = false;
    notify(8);
    ai_active = true;
    assert(input_accepted == 1);
    encrypt_link();  /* Duplicate success does not start a second input session. */
    assert(input_starts == 1 && input_trust);
    link.sec_state.encrypted = false;
    notify(8);
    assert(input_accepted == 1);
    cc_encryption_changed(8, 0);  /* A successful status cannot override the actual link state. */
    assert(s_cc_phase == CC_CLOSING && disconnects == 1 && !input_trust);
    notify(8);
    assert(input_accepted == 1);
    cc_release();

    first_connect();
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_CONNECT_ERROR && disconnects);
    cc_release();

    first_connect();
    stage_keys();
    encrypt_link();
    assert(s_cc_phase == CC_VERIFY && !stored && !s_cc_has_identity && !input_starts);
    cc_hid_discovered(8, &found, &hid, NULL);
    assert(s_cc_phase == CC_VERIFY && !stored && !input_starts);
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_cc_phase == CC_LINKED && s_cc_has_identity && stored == DUCK_BOND_BOTH && input_starts == 1);
    struct ble_gap_event disconnected = {.type = BLE_GAP_EVENT_DISCONNECT, .disconnect = {{8}, 0}};
    cc_gap_event(&disconnected, NULL);
    assert(s_cc_phase == CC_IDLE && s_search_state == DIRECT_BLE_SEARCH_IDLE && !input_trust);
    assert(s_cc_link_view == DIRECT_BLE_REMOTE_OFFLINE);
    notify(8);
    assert(!input_accepted);

    first_connect();
    cc_hid_discovered(8, &found, &hid, NULL);
    cc_hid_discovered(8, &found, &hid, NULL);
    cc_hid_discovered(8, &done, NULL, NULL);
    stage_keys();
    encrypt_link();
    assert(s_cc_phase == CC_LINKED && s_cc_has_identity && stored == DUCK_BOND_BOTH && !input_starts);
    cc_release();

    first_connect();
    stage_keys();
    encrypt_link();
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_cc_phase == CC_CLOSING && !stored && !s_cc_has_identity);
    cc_release();

    first_connect();
    verify_hid();
    stage_keys();
    link.peer_id_addr.val[0] = 2;
    encrypt_link();
    assert(s_cc_phase == CC_CLOSING && !stored && !s_cc_has_identity && !input_starts);
    cc_release();

    first_connect();
    verify_hid();
    stage_keys();
    keys[0] = keys[1] = ltk.sec;
    stored = DUCK_BOND_BOTH;  /* A preexisting identity discovered at commit must not be touched. */
    encrypt_link();
    assert(s_cc_phase == CC_CLOSING && !s_cc_has_identity && !s_cc_key_writes);
    cc_release();
    assert(stored == DUCK_BOND_BOTH);

    first_connect();
    verify_hid();
    trusted_identity = true;  /* An identity disclosed late must not replace a FlashDuck key. */
    assert(our_key() == BLE_HS_EAUTHEN && !stored);
    encrypt_link();
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && !s_cc_has_identity);
    cc_release();

    /* Both builds reject short keys. Only the opt-in build can stage and
     * commit a full-size Legacy pair, and only on the outbound HID link. */
    union ble_store_value legacy = ltk;
    legacy.sec.sc = false;
    for (unsigned use_legacy = 0; use_legacy < 2; ++use_legacy) {
        first_connect();
        verify_hid();
        union ble_store_value candidate = use_legacy ? legacy : ltk;
        if (!use_legacy) candidate.sec.key_size = 15;
        if (use_legacy && CONFIG_BT_NIMBLE_SM_LEGACY) {
            assert(ble_store_write_peer_sec(&candidate.sec) == BLE_HS_EAGAIN);
            assert(ble_store_write_our_sec(&candidate.sec) == BLE_HS_EAGAIN);
            assert(!stored && !s_cc_has_identity);
            encrypt_link();
            assert(s_search_state == DIRECT_BLE_SEARCH_IDLE && s_cc_link_view == DIRECT_BLE_REMOTE_CONNECTED && s_cc_phase == CC_LINKED);
            assert(stored == DUCK_BOND_BOTH && !keys[0].sc && !keys[1].sc && s_cc_has_identity);
            assert(foreign_bond && !s_cc_exclusive && ble_hs_cfg.sm_sec_lvl == 3);
        } else {
            assert(ble_store_write_peer_sec(&candidate.sec) == BLE_HS_EAUTHEN);
            assert(!s_cc_pending_mask && s_cc_store_failed);
            encrypt_link();
            assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && s_cc_phase == CC_CLOSING);
            assert(!stored && !s_cc_has_identity && foreign_bond);
        }
        cc_release();
        assert(s_cc_phase == CC_IDLE && !s_cc_exclusive && ble_hs_cfg.sm_sec_lvl == 3);
    }

    if (CONFIG_BT_NIMBLE_SM_LEGACY) {
        first_connect();
        verify_hid();
        assert(ble_store_write_peer_sec(&legacy.sec) == BLE_HS_EAGAIN);
        assert(our_key() == BLE_HS_EAGAIN);
        encrypt_link();
        assert(s_cc_phase == CC_CLOSING && !stored && !s_cc_has_identity); /* Mixed SC and Legacy. */
        cc_release();

        first_connect();
        verify_hid();
        s_reject_conn = 7; /* Peripheral connection raced the advertising stop. */
        assert(ble_store_write_peer_sec(&legacy.sec) == BLE_HS_EAUTHEN);
        assert(!stored && !s_cc_pending_mask);
        cc_release();
    }

    /* Inbound store gate stays authenticated SC even during enrollment.
     * Simulate passkey approval to isolate the stored key policy. */
    first_connect();
    cc_release();
    s_conn = 7;
    s_passkey_injected = true;
    legacy.sec.authenticated = true;
    assert(ble_store_write_peer_sec(&legacy.sec) == BLE_HS_EAUTHEN);
    assert(s_store_failed && !s_key_writes && !stored);
    s_store_failed = false;
    assert(our_key() == BLE_HS_EAUTHEN); /* Unauthenticated SC Just Works. */
    assert(s_store_failed && !s_key_writes && !stored);
    s_store_failed = s_passkey_injected = false;

    for (unsigned fail = DUCK_BOND_OUR; fail <= DUCK_BOND_BOTH; ++fail) {
        first_connect();
        verify_hid();
        fail_write_mask = fail == DUCK_BOND_BOTH ? 0 : fail;
        fail_save = fail == DUCK_BOND_BOTH;
        stage_keys();
        encrypt_link();
        assert(s_cc_phase == CC_CLOSING && s_cc_has_identity == !fail_save && !input_starts);
        assert(stored == (fail_save ? 0 : fail == DUCK_BOND_OUR ? DUCK_BOND_OUR : DUCK_BOND_BOTH));
        cc_release();
        assert(!stored && s_cc_storage_ok);  /* Roll back both RAM and persisted entries. */
    }

    first_connect();
    assert(cc_forget_keys() && !deletes && !privacy_removes);
    s_cc_bond = ltk.sec.peer_addr;
    s_cc_has_identity = true;
    keys[0] = keys[1] = ltk.sec;
    stored = DUCK_BOND_BOTH;
    trusted_identity = true;
    assert(!cc_forget_keys() && !deletes && !privacy_removes && stored == DUCK_BOND_BOTH);
    trusted_identity = false;
    privacy_status = 0x20c;
    assert(!cc_forget_keys() && !deletes && privacy_removes == 1 && stored == DUCK_BOND_BOTH);
    privacy_status = BLE_HS_HCI_ERR(BLE_ERR_UNK_CONN_ID);
    fail_delete = 9;
    assert(!cc_forget_keys() && deletes == 1 && stored == DUCK_BOND_BOTH);
    assert(!s_cc_storage_ok);
    fail_delete = 0;
    s_cc_storage_ok = true; /* Simulate reloading the persisted store after reboot. */
    assert(cc_forget_keys() && deletes == 2 && !stored && foreign_bond && s_cc_has_identity);
    assert(cc_forget_keys() && deletes == 3 && !stored && foreign_bond); /* Idempotent on retry. */
    verify_hid();
    cc_encryption_changed(8, BLE_HS_ENOTCONN);
    assert(s_cc_phase == CC_PAIR && !disconnects); /* Wait for the actual GAP reason. */
    stage_keys();
    encrypt_link();
    assert(s_cc_phase == CC_LINKED && s_cc_has_identity && stored == DUCK_BOND_BOTH);
    s_ready = true;
    advertising = true;
    s_search_state = DIRECT_BLE_SEARCHING;
    s_conn = 7; /* An active FlashDuck control connection blocks cleanup. */
    scan_start_on_host(NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_BUSY && s_cc_phase == CC_LINKED && !disconnects);
    assert(stored == DUCK_BOND_BOTH && deletes == 3 && advertising && input_trust);
    s_conn = DUCK_CONN_NONE;
    notify(8);
    assert(input_accepted == 1);
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_RESTART && disconnects == 1 && !scans && !restarts && !input_trust);
    assert(stored == DUCK_BOND_BOTH && deletes == 3 && !advertising);
    notify(8);
    assert(input_accepted == 1);
    const struct ble_gap_event lost = {
        .type = BLE_GAP_EVENT_DISCONNECT,
        .disconnect = {{8}, BLE_HS_HCI_ERR(BLE_ERR_REM_USER_CONN_TERM)},
    };
    struct ble_gap_event gap = lost;
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_IDLE && restarts == 1 && s_cc_exclusive);
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_SCAN && scans == 1 && deletes == 4 && !stored && foreign_bond);

    s_cc_phase = CC_CONNECT; /* A matching scan report initiated GAP connect. */
    s_cc_target = link.peer_ota_addr = link.peer_id_addr;
    link.sec_state.encrypted = link.sec_state.bonded = false;
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_CONNECT, .connect = {8, 0}};
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_VERIFY && security_requests == 1 && hid_requests == 1);
    verify_hid();
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = {8, BLE_HS_ENOTCONN}};
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_PAIR && disconnects == 1);
    gap = lost;
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_IDLE && s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR);
    assert(disconnects == 1 && !stored && foreign_bond && s_cc_has_identity && !s_cc_exclusive);

    /* The same owner can try again after a failed handshake. Its marker is
     * still present, but no stale LTK may be used or written before HID. */
    security_requests = hid_requests = 0;
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_SCAN && scans == 2 && deletes == 5 && !stored);
    s_cc_phase = CC_CONNECT;
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_CONNECT, .connect = {8, 0}};
    cc_gap_event(&gap, NULL);
    const union ble_store_value *fresh = CONFIG_BT_NIMBLE_SM_LEGACY ? &legacy : &ltk;
    assert(ble_store_write_our_sec(&fresh->sec) == BLE_HS_EAGAIN);
    assert(ble_store_write_peer_sec(&fresh->sec) == BLE_HS_EAGAIN);
    link.sec_state.encrypted = link.sec_state.bonded = true;
    link.sec_state.key_size = 16;
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = {8, 0}};
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_VERIFY && !stored && s_cc_security_confirmed);
    cc_hid_discovered(8, &found, &hid, NULL);
    assert(s_cc_phase == CC_VERIFY && !stored);
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_IDLE && s_cc_link_view == DIRECT_BLE_REMOTE_CONNECTED && s_cc_phase == CC_LINKED);
    assert(stored == DUCK_BOND_BOTH && foreign_bond && cc_identity_matches(&link.peer_id_addr));
    assert(security_requests == 1 && hid_requests == 1 && !s_cc_exclusive && ble_hs_cfg.sm_sec_lvl == 3);

    /* A second successful command must start fresh even with a live,
     * already-bonded HID link. Verify the full event sequence again. */
    security_requests = hid_requests = 0;
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_RESTART && stored == DUCK_BOND_BOTH && scans == 2 && deletes == 5);
    gap = lost;
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_IDLE && restarts == 2 && stored == DUCK_BOND_BOTH);
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_SCAN && scans == 3 && deletes == 6 && !stored && foreign_bond);
    s_cc_phase = CC_CONNECT;
    link.sec_state.encrypted = link.sec_state.bonded = false;
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_CONNECT, .connect = {8, 0}};
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_VERIFY && security_requests == 1 && hid_requests == 1);
    verify_hid();
    assert(ble_store_write_our_sec(&fresh->sec) == BLE_HS_EAGAIN);
    assert(ble_store_write_peer_sec(&fresh->sec) == BLE_HS_EAGAIN);
    encrypt_link();
    assert(s_search_state == DIRECT_BLE_SEARCH_IDLE && s_cc_link_view == DIRECT_BLE_REMOTE_CONNECTED && s_cc_phase == CC_LINKED);
    assert(stored == DUCK_BOND_BOTH && foreign_bond && cc_identity_matches(&link.peer_id_addr));
    assert(keys[0].sc == fresh->sec.sc && keys[1].sc == fresh->sec.sc);
    cc_release();

    /* Reproduce the old image: privacy startup bypassed staging, so SMP
     * succeeded and left durable keys, but app-level confirmation failed. */
    first_connect();
    verify_hid();
    __real_ble_store_config_init();
    cc_gap_event(&paired, NULL);
    assert(ble_store_write_our_sec(&fresh->sec) == 0);
    assert(ble_store_write_peer_sec(&fresh->sec) == 0);
    assert(stored == DUCK_BOND_BOTH && !s_cc_pending_mask && !s_cc_store_failed);
    encrypt_link();
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && !s_cc_has_identity);
    gap = lost;
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_IDLE && stored == DUCK_BOND_BOTH);

    /* Starting the fixed image reinstalls the gate but must not silently
     * adopt or delete records that the old image never marked as owned. */
    __wrap_ble_store_config_init();
    assert(!ble_hs_cfg.store_status_cb && ble_hs_cfg.store_write_cb == record_store_write);
    assert(cc_forget_keys() && !deletes && !privacy_removes && stored == DUCK_BOND_BOTH);
    s_cc_phase = CC_CONNECT;
    s_cc_target = link.peer_ota_addr = link.peer_id_addr;
    gap = (struct ble_gap_event){.type = BLE_GAP_EVENT_CONNECT, .connect = {8, 0}};
    cc_gap_event(&gap, NULL);
    assert(s_cc_phase == CC_CLOSING && !security_requests && !hid_requests && !deletes);
    gap = lost;
    cc_gap_event(&gap, NULL);
    assert(stored == DUCK_BOND_BOTH && foreign_bond && s_cc_phase == CC_IDLE);

    first_connect();
    verify_hid();
    s_cc_has_identity = true;
    s_cc_bond = foreign_peer;
    stage_keys();
    encrypt_link();
    assert(s_cc_phase == CC_CLOSING && same_identity(&s_cc_bond, &foreign_peer) && !stored);
    cc_release();

    first_connect();
    cc_release();
    s_cc_has_identity = true;
    s_cc_bond = ltk.sec.peer_addr;
    keys[0] = keys[1] = ltk.sec;
    stored = DUCK_BOND_BOTH;
    const unsigned scans_before_storage_failure = scans;
    s_until_us = esp_timer_get_time() + 1;
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_BUSY && !deletes && !privacy_removes);
    assert(scans == scans_before_storage_failure);
    s_until_us = 0;
    skip_peer_delete = true; /* Simulate a misleading success with an LTK still in the store. */
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && !s_cc_storage_ok);
    assert(stored == DUCK_BOND_PEER && foreign_bond && deletes == 1 && scans == scans_before_storage_failure);
    s_search_state = DIRECT_BLE_SEARCHING;
    scan_start_on_host(NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && deletes == 1 && scans == scans_before_storage_failure);

    first_connect();
    verify_hid();
    stage_keys();
    cc_timeout(NULL);
    assert(s_search_state == DIRECT_BLE_SEARCH_PAIR_ERROR && disconnects && ble_hs_cfg.sm_mitm);
    cc_release();
    reconnect_cases();
    return 0;
}

static void reconnect_cases(void) {
    struct ble_gap_event connected = {.type = BLE_GAP_EVENT_CONNECT, .connect = {8, 0}};
    struct ble_gap_event lost = {.type = BLE_GAP_EVENT_DISCONNECT, .disconnect = {{8}, 0}};
    struct ble_gap_event timeout = {.type = BLE_GAP_EVENT_CONNECT, .connect = {0, BLE_HS_ENOTCONN}};
    first_connect();
    cc_release();
    s_cc_bond = ltk.sec.peer_addr;
    s_cc_has_identity = true;
    keys[0] = keys[1] = ltk.sec;
    keys[1].ltk[0] = 0xdd;
    keys[0].sc = keys[1].sc = !CONFIG_BT_NIMBLE_SM_LEGACY;
    if (CONFIG_BT_NIMBLE_SM_LEGACY) {
        keys[1].ediv = 0xabcd;
        keys[1].rand_num = UINT64_C(0x1234567887654321);
    }
    stored = DUCK_BOND_BOTH;
    s_search_state = DIRECT_BLE_SEARCH_IDLE;
    s_ready = false;
    host_sync();
    assert(s_ready && advertising && s_cc_retry == CC_RECONNECT_FIRST_MS);
    s_conn = 4;
    cc_reconnect_on_host(NULL);
    s_conn = DUCK_CONN_NONE;
    s_until_us = 2;
    cc_reconnect_on_host(NULL);
    s_until_us = 0;
    assert(!connects && advertising && s_cc_retry == CC_RECONNECT_MIN_MS && !s_cc_exclusive);
    keys[1].ltk_present = false;
    cc_reconnect_on_host(NULL);
    assert(!connects && stored == DUCK_BOND_BOTH && !deletes);
    keys[1].ltk_present = true;
    trusted_identity = true;
    cc_reconnect_on_host(NULL);
    assert(!connects && !deletes);
    trusted_identity = false;

    direct_ble_remote_link_t remote;
    assert(direct_ble_chromecast_search_view(&remote) == DIRECT_BLE_SEARCH_IDLE);
    assert(remote == DIRECT_BLE_REMOTE_OFFLINE);
    cc_reconnect_on_host(NULL);
    assert(connects == 1 && s_cc_phase == CC_CONNECT && !advertising);
    assert(direct_ble_chromecast_search_view(&remote) == DIRECT_BLE_SEARCH_IDLE);
    assert(remote == DIRECT_BLE_REMOTE_CONNECTING);
    cc_gap_event(&timeout, NULL);
    assert(s_cc_phase == CC_IDLE && advertising && s_cc_retry == CC_RECONNECT_MIN_MS);
    assert(direct_ble_chromecast_search_view(&remote) == DIRECT_BLE_SEARCH_IDLE);
    assert(remote == DIRECT_BLE_REMOTE_OFFLINE);
    cc_reconnect_on_host(NULL);
    link.peer_ota_addr = s_cc_bond;
    link.peer_id_addr = foreign_peer;
    cc_gap_event(&connected, NULL);
    assert(s_cc_phase == CC_CLOSING && !encryption_requests && !hid_requests && !deletes);
    cc_gap_event(&lost, NULL);
    assert(advertising && s_cc_retry == 2 * CC_RECONNECT_MIN_MS);
    cc_reconnect_on_host(NULL);
    link.peer_id_addr = s_cc_bond;
    cc_gap_event(&connected, NULL);
    assert(s_cc_phase == CC_RESUME_ENC && encryption_requests == 1 && !security_requests && !hid_requests);
    cc_timeout(NULL);
    assert(s_cc_phase == CC_CLOSING && s_cc_conn == 8);
    struct os_mbuf pair_req = {1}, pair_rsp = {2}, other = {5}, bad = {-1};
    assert(__wrap_ble_sm_tx(8, &pair_req) == BLE_HS_EAUTHEN);
    assert(__wrap_ble_sm_tx(8, &pair_rsp) == BLE_HS_EAUTHEN);
    assert(__wrap_ble_sm_tx(8, &bad) == BLE_HS_EAUTHEN && !tx_calls && tx_frees == 3);
    cc_gap_event(&lost, NULL);
    cc_reconnect_on_host(NULL);
    cc_gap_event(&connected, NULL);
    assert(s_cc_phase == CC_RESUME_ENC && our_key() == BLE_HS_EAUTHEN);
    encrypt_link(); /* An unexpected write fails closed even if encryption succeeds. */
    assert(s_cc_phase == CC_CLOSING && !hid_requests && !input_starts);
    cc_gap_event(&lost, NULL);
    cc_reconnect_on_host(NULL);
    link.sec_state.encrypted = link.sec_state.bonded = false;
    cc_gap_event(&connected, NULL);
    notify(8);
    assert(!input_accepted && !input_starts);
    encrypt_link();
    assert(s_cc_phase == CC_RESUME_HID && hid_requests == 1 && !input_starts);
    cc_hid_discovered(8, &found, &hid, NULL);
    cc_hid_discovered(8, &done, NULL, NULL);
    assert(s_cc_phase == CC_LINKED && !s_cc_exclusive && !s_cc_resuming && advertising);
    assert(input_starts == 1 && input_trust);
    assert(direct_ble_chromecast_search_view(&remote) == DIRECT_BLE_SEARCH_IDLE);
    assert(remote == DIRECT_BLE_REMOTE_CONNECTED);
    notify(8);
    assert(input_accepted == 1);
    assert(__wrap_ble_sm_tx(8, &pair_req) == BLE_HS_EAUTHEN && tx_frees == 4);
    assert(__wrap_ble_sm_tx(9, &pair_req) == 17 && __wrap_ble_sm_tx(8, &other) == 17 && tx_calls == 2);
    cc_gap_event(&lost, NULL);
    assert(!input_trust && s_cc_retry == CC_RECONNECT_MIN_MS);
    assert(direct_ble_chromecast_search_view(&remote) == DIRECT_BLE_SEARCH_IDLE);
    assert(remote == DIRECT_BLE_REMOTE_OFFLINE);
    notify(8);
    assert(input_accepted == 1);
    assert(stored == DUCK_BOND_BOTH && !deletes && !privacy_removes && foreign_bond && !security_requests);

    cc_reconnect_on_host(NULL);
    link.sec_state.encrypted = link.sec_state.bonded = false;
    cc_gap_event(&connected, NULL);
    encrypt_link();
    cc_hid_discovered(8, &done, NULL, NULL); /* The previous HID handles cannot carry over. */
    assert(s_cc_phase == CC_CLOSING && input_starts == 1 && !input_trust && !deletes);
    cc_gap_event(&lost, NULL);
    cc_reconnect_on_host(NULL);
    unsigned queued = restarts;
    assert(direct_ble_connect_chromecast() == ESP_OK && restarts == queued + 1);
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_CONNECT && s_search_state == DIRECT_BLE_SEARCHING && !deletes);
    cc_gap_event(&timeout, NULL);
    assert(s_cc_phase == CC_IDLE && restarts == queued + 2 && !deletes);
    scan_start_on_host(NULL);
    assert(s_cc_phase == CC_SCAN && !s_cc_retry && deletes == 1 && privacy_removes == 1 && !stored && foreign_bond);
}
'''


TRACE_FAKES = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum { CC_IDLE, CC_VERIFY, CC_PAIR, BLE_HCI_PB_FIRST_FLUSH=2, BLE_L2CAP_CID_SM=6 };
static int s_cc_phase = CC_VERIFY;
static bool s_cc_relaxed = true;
#define FLASHDUCK_CHROMECAST_SMP_TRACE 1
#define BLE_HS_EAUTHEN 11
#define DUCK_CONN_NONE UINT16_MAX
static uint16_t s_cc_conn = 8;
static char last_log[120];
#define ESP_LOGI(tag, ...) ((void)snprintf(last_log, sizeof last_log, __VA_ARGS__))
struct os_mbuf { const uint8_t *data; int len, readable; };
static int os_mbuf_copydata(const struct os_mbuf *om, int off, int len, void *out) {
    assert(off >= 0 && len >= 0 && off + len <= om->readable);
    if (off + len > om->len) return -1;
    memcpy(out, om->data + off, len);
    return 0;
}
int __real_ble_sm_tx(uint16_t h, struct os_mbuf *om) { assert(h && om); return 17; }
void os_mbuf_free_chain(struct os_mbuf *om) { assert(om); }
int __real_ble_l2cap_rx(uint16_t h, uint8_t pb, struct os_mbuf *om) { assert(h && pb && om); return 23; }
'''

TRACE_CASES = r'''
int main(void) {
    const uint8_t req[] = {1, 3, 0, 9, 16, 3, 3};
    /* Replay the captured negotiation (metadata only). The request has SC,
     * the peer response does not, and failure originates on our TX side. */
    const uint8_t rsp[] = {7, 0, 6, 0, 2, 3, 0, 5, 16, 3, 3};
    const uint8_t local_fail[] = {5, 3};
    const uint8_t key[] = {12, 0xff, 0xff};
    const uint8_t fail[] = {2, 0, 6, 0, 5, 3};
    const uint8_t att[] = {2, 0, 4, 0, 5, 3};
    struct os_mbuf buf = {req, sizeof req, sizeof req};
    assert(__wrap_ble_sm_tx(9, &buf) == 17 && !s_cc_smp_count);
    assert(__wrap_ble_sm_tx(8, &buf) == 17 && s_cc_smp_count == 1);
    assert(s_cc_smp_trace[0].tx && s_cc_smp_trace[0].auth == 9 && s_cc_smp_trace[0].size == 16);
    buf = (struct os_mbuf){rsp, sizeof rsp, sizeof rsp};
    assert(__wrap_ble_l2cap_rx(8, BLE_HCI_PB_FIRST_FLUSH, &buf) == 23 && s_cc_smp_count == 2);
    assert(!s_cc_smp_trace[1].tx && s_cc_smp_trace[1].auth == 5 && s_cc_smp_trace[1].responder == 3);
    buf = (struct os_mbuf){local_fail, sizeof local_fail, sizeof local_fail};
    assert(__wrap_ble_sm_tx(8, &buf) == 17 && s_cc_smp_count == 3);
    cc_smp_trace_flush();
    assert(!s_cc_smp_count && strstr(last_log, "TX op=0x05 reason=0x03"));

    /* Other trace cases: cryptographic payloads are not read, ATT traffic
     * is ignored, and a peer-originated failure is identified as RX. */
    buf = (struct os_mbuf){key, sizeof key, 1};
    assert(__wrap_ble_sm_tx(8, &buf) == 17 && s_cc_smp_count == 1);
    assert(s_cc_smp_trace[0].op == 12 && s_cc_smp_trace[0].failure == 0);
    buf = (struct os_mbuf){att, sizeof att, 4};
    assert(__wrap_ble_l2cap_rx(8, BLE_HCI_PB_FIRST_FLUSH, &buf) == 23 && s_cc_smp_count == 1);
    buf = (struct os_mbuf){fail, sizeof fail, sizeof fail};
    assert(__wrap_ble_l2cap_rx(8, BLE_HCI_PB_FIRST_FLUSH, &buf) == 23 && s_cc_smp_count == 2);
    cc_smp_trace_flush();
    assert(!s_cc_smp_count && strstr(last_log, "RX op=0x05 reason=0x03"));
    s_cc_phase = CC_IDLE;
    buf.readable = 0;
    assert(__wrap_ble_l2cap_rx(8, BLE_HCI_PB_FIRST_FLUSH, &buf) == 23 && !s_cc_smp_count);
    return 0;
}
'''


def main():
    source = (MAIN / 'direct_ble.c').read_text()
    key_policy = source[source.index('static bool key_is_secure'):source.index('static bool keys_are_secure')]
    store = source[source.index('static bool cc_identity_matches'):source.index('#ifndef FLASHDUCK_WOODEN_DOG\nstatic int pairing_access')]
    setup = source[source.index('static void scan_finish'):source.index('static bool cc_connectable')]
    start = source[source.index('static void cc_reconnect_on_host'):source.index('static void reset_connection_state')]
    sync = source[source.index('static void host_sync'):source.index('static void host_task')]
    manual = source[source.index('esp_err_t direct_ble_connect_chromecast'):source.index('esp_err_t direct_ble_start(void)')]
    ops_start = source.index('enum { CC_SMP_PAIR_REQ')
    smp_ops = source[ops_start:source.index('\n', ops_start) + 1]
    tx_guard = source[source.index('int __real_ble_sm_tx'):source.index('static bool s_passkey_injected')]
    with tempfile.TemporaryDirectory(prefix='flashduck-chromecast-setup-') as directory:
        tmp = Path(directory)
        (tmp / 'esp_err.h').write_text('typedef int esp_err_t;\n')
        (tmp / 'host.c').write_text(Fakes + smp_ops + tx_guard + key_policy + store + setup + start + sync + manual + CASES)
        exe = tmp / 'host'
        for legacy in (0, 1):
            subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-pedantic', f'-DCONFIG_BT_NIMBLE_SM_LEGACY={legacy}', '-I', directory, '-I', str(MAIN),
                            str(tmp / 'host.c'), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
        trace = source[source.index('/* Diagnostic builds only.'):source.index('#else\n#define cc_smp_trace_flush')]
        (tmp / 'trace.c').write_text(TRACE_FAKES + smp_ops + trace + tx_guard + TRACE_CASES)
        trace_exe = tmp / 'trace'
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', str(tmp / 'trace.c'), '-o', str(trace_exe)], check=True)
        subprocess.run([str(trace_exe)], check=True)
    print('PASS Chromecast setup: stored-bond reconnect, scoped cleanup, input lifecycle, rollback and SMP guard/trace')


if __name__ == '__main__':
    main()
