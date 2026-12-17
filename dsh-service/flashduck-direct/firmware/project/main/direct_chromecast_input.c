#include "direct_chromecast_input.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "direct_app.h"
#include "direct_chromecast_keys.h"
#ifdef FLASHDUCK_WOODEN_DOG
#include "dog_motor.h"
#else
#include "direct_asr_wire.h"
#include "direct_chromecast_atvv.h"
#include "direct_turn.h"
#include "direct_tts.h"
#include "esp_heap_caps.h"
#endif
#include "esp_log.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "os/os_mbuf.h"

#define CC_REPORT 0x2a4d
#define CC_CCCD 0x2902
#define CC_REPORT_REF 0x2908
#define CC_SUB_PROPS (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE)
#define CC_MAX_REPORTS 12
#define CC_CAPS_MS 4000
#define CC_CAPTURE_MS 10000
#define CC_MIN_AUDIO_SAMPLES (DUCK_ASR_HZ / 5u)
#define CC_KEY_LOG_GAP_US INT64_C(100000)
#define ATVV_UUID(n) BLE_UUID128_INIT(0x64, 0xb6, 0x17, 0xf6, 0x01, 0xaf, 0x7d, 0xbc, \
                                      0x05, 0x4f, 0x21, 0x5a, (n), 0x00, 0x5e, 0xab)

static const char *const TAG = "duck_cc_input";
#ifndef FLASHDUCK_WOODEN_DOG
static const ble_uuid128_t atvv_service = ATVV_UUID(1), atvv_tx = ATVV_UUID(2);
static const ble_uuid128_t atvv_audio = ATVV_UUID(3), atvv_ctl = ATVV_UUID(4);
#endif
static const ble_uuid16_t hid_report = BLE_UUID16_INIT(CC_REPORT), pnp_id = BLE_UUID16_INIT(0x2a50);
static const ble_uuid16_t cccd_uuid = BLE_UUID16_INIT(CC_CCCD), ref_uuid = BLE_UUID16_INIT(CC_REPORT_REF);

typedef enum {
    INPUT_OFF, INPUT_MTU, HID_PNP, HID_CHRS, HID_DSCS, HID_REF, HID_SUB,
    ATVV_SERVICE, ATVV_CHRS, ATVV_CTL_DSCS, ATVV_CTL_SUB, ATVV_AUDIO_DSCS,
    ATVV_AUDIO_SUB, ATVV_CAPS, ATVV_READY,
} stage_t;

typedef struct {
    uint16_t val, end, cccd, ref;
    uint8_t props;
} endpoint_t;

/* Procedures are serialized. One descriptor range never includes the next
 * characteristic, including when that next characteristic isn't used. */
static struct {
    bool (*trusted)(uint16_t);
    uint16_t conn, hid_start, hid_end, svc_start, svc_end, last_decl;
    stage_t stage;
    endpoint_t reports[CC_MAX_REPORTS], tx, ctl, audio, *last;
    unsigned reports_count, report_index, report_matches;
    endpoint_t key;
    direct_cc_keys_t keys;
    bool matching_pnp, key_ready, key_neutral;
    int64_t key_log_after;
#ifndef FLASHDUCK_WOODEN_DOG
    direct_cc_key_t drive_key;
    uint16_t frame_bytes;
    uint8_t *wav;
    int64_t until_us;
    bool ignore_until_stop;
    direct_chromecast_atvv_audio_t decoder;
#endif
} in;
#ifndef FLASHDUCK_WOODEN_DOG
static struct ble_npl_callout deadline;
#endif
static uintptr_t generation;

/* The NimBLE host publishes one recent press, independently of whether the
 * requested action was admitted. The display polls without taking a lock. */
enum { FEEDBACK_CODE_BITS = 3, FEEDBACK_MS = 1100 };
#define FEEDBACK_TIME_MASK (UINT32_MAX >> FEEDBACK_CODE_BITS)
static _Atomic(uint32_t) key_feedback;
static const char *const key_labels[] = {NULL, "UP", "DOWN", "LEFT", "RIGHT", "VOICE", "BACK"};
enum { FEEDBACK_UP = 1, FEEDBACK_DOWN, FEEDBACK_LEFT, FEEDBACK_RIGHT, FEEDBACK_VOICE, FEEDBACK_BACK };

#ifndef FLASHDUCK_WOODEN_DOG
static void show_key(unsigned code, int64_t now_us)
{
    const uint32_t stamp = (uint32_t)(now_us / 1000) & FEEDBACK_TIME_MASK;
    atomic_store(&key_feedback, (stamp << FEEDBACK_CODE_BITS) | code);
}

#endif

const char *direct_cc_input_feedback(uint64_t now_ms)
{
    uint32_t event = atomic_load(&key_feedback);
    if (!event) return NULL;
    const uint32_t stamp = event >> FEEDBACK_CODE_BITS;
    const uint32_t elapsed = ((uint32_t)now_ms - stamp) & FEEDBACK_TIME_MASK;
    /* now_ms may have been sampled just before the producer published. */
    if (elapsed < FEEDBACK_MS || elapsed > FEEDBACK_TIME_MASK / 2u)
        return key_labels[event & ((1u << FEEDBACK_CODE_BITS) - 1u)];
    (void)atomic_compare_exchange_strong(&key_feedback, &event, 0);
    return NULL;
}

static bool input_link(uint16_t conn)
{
    return in.trusted && conn == in.conn && in.trusted(conn);
}

static bool current(uint16_t conn, const void *arg)
{
    return (uintptr_t)arg == generation && input_link(conn);
}

static void *cookie(void)
{
    return (void *)generation;
}

#ifndef FLASHDUCK_WOODEN_DOG
static void discard_wav(uint8_t *wav)
{
    if (!wav) return;
    volatile uint8_t *bytes = wav;
    for (size_t i = 0; i < DUCK_ASR_WAV_SIZE; ++i) bytes[i] = 0;
    free(wav);
}

static void capture_end(bool complete)
{
    if (!in.wav) return;
    ble_npl_callout_stop(&deadline);
    uint8_t *wav = in.wav;
    in.wav = NULL;
    in.until_us = 0;
    const size_t samples = complete ? direct_chromecast_atvv_finish(&in.decoder) : 0;
    memset(&in.decoder, 0, sizeof(in.decoder));
    if (samples >= CC_MIN_AUDIO_SAMPLES && direct_turn_end_remote_capture(wav)) {
        ESP_LOGI(TAG, "Chromecast remote microphone submitted (%u samples)", (unsigned)samples);
        return;
    }
    (void)direct_turn_end_remote_capture(NULL);
    discard_wav(wav);
    ESP_LOGI(TAG, "Chromecast remote microphone discarded (%u samples)", (unsigned)samples);
}

static void stop_drive(void)
{
    if (in.drive_key == DIRECT_CC_KEY_NONE) return;
    in.drive_key = DIRECT_CC_KEY_NONE;
    direct_app_remote_chromecast_stop();
}

#endif

void direct_cc_input_reset(void)
{
#ifdef FLASHDUCK_WOODEN_DOG
    dog_motor_link_lost();
#else
    stop_drive();
    ble_npl_callout_stop(&deadline);
    capture_end(false);
#endif
    memset(&in, 0, sizeof(in));
    atomic_store(&key_feedback, 0);
    ++generation;
}

#ifndef FLASHDUCK_WOODEN_DOG
static void atvv_failed(int status)
{
    ble_npl_callout_stop(&deadline);
    capture_end(false);
    in.stage = INPUT_OFF; /* The HID subscription is independent. */
    in.frame_bytes = 0;
    in.until_us = 0;
    ESP_LOGW(TAG, "Chromecast remote microphone unavailable (ATVV status %d)", status);
}

static bool arm_deadline(unsigned ms)
{
    in.until_us = esp_timer_get_time() + (int64_t)ms * 1000;
    return ble_npl_callout_reset(&deadline, ble_npl_time_ms_to_ticks32(ms)) == 0;
}

static void deadline_expired(struct ble_npl_event *event)
{
    (void)event;
    if (!in.until_us) return;
    const int64_t remaining = in.until_us - esp_timer_get_time();
    /* FreeRTOS may already have queued an event when the callout is stopped.
     * Recheck the current deadline; it may belong to a later connection/clip. */
    if (remaining > 0 && ble_npl_callout_reset(&deadline,
                           ble_npl_time_ms_to_ticks32((remaining + 999) / 1000) + 1) == 0) return;
    if (in.stage == ATVV_CAPS) atvv_failed(BLE_HS_ETIMEOUT);
    else if (in.wav) {
        capture_end(false); /* No release: never send a partial session. */
        in.ignore_until_stop = true;
    }
}

static bool deadline_ready;

#endif

void direct_cc_input_init(void)
{
#ifndef FLASHDUCK_WOODEN_DOG
    deadline_ready = ble_npl_callout_init(&deadline, nimble_port_get_dflt_eventq(), deadline_expired, NULL) == 0;
#endif
}

static bool get_attr(const struct ble_gatt_attr *attr, uint16_t handle, uint8_t *out, size_t len)
{
    return attr && attr->handle == handle && attr->om && OS_MBUF_PKTLEN(attr->om) == len &&
           os_mbuf_copydata(attr->om, 0, len, out) == 0;
}

#ifndef FLASHDUCK_WOODEN_DOG
static void discover_atvv(void);
#endif
static void next_report(void);
static void read_descriptors(endpoint_t *ep);
static void subscribe(endpoint_t *ep);
static void end_hid(int status)
{
    in.key = (endpoint_t){0};
    ESP_LOGW(TAG, "Chromecast direction reports unavailable (HID status %d)", status);
#ifndef FLASHDUCK_WOODEN_DOG
    discover_atvv();
#endif
}

static int ref_read(uint16_t conn, const struct ble_gatt_error *error,
                    struct ble_gatt_attr *attr, void *arg)
{
    if (!current(conn, arg) || in.stage != HID_REF) return 0;
    const endpoint_t *ep = &in.reports[in.report_index - 1];
    uint8_t ref[2];
    if (error->status != 0 || !get_attr(attr, ep->ref, ref, sizeof(ref))) {
        end_hid(error->status ? error->status : BLE_HS_EBADDATA);
        return 0;
    }
    if (direct_cc_keys_report_ref(ref, sizeof(ref))) {
        in.key = *ep;
        ++in.report_matches;
    }
    next_report();
    return 0;
}

static int descriptor_found(uint16_t conn, const struct ble_gatt_error *error, uint16_t owner,
                            const struct ble_gatt_dsc *dsc, void *arg)
{
    if (!current(conn, arg)) return BLE_HS_EDONE;
    const stage_t stage = in.stage;
    endpoint_t *ep;
    switch (stage) {
    case HID_DSCS: ep = &in.reports[in.report_index - 1]; break;
#ifndef FLASHDUCK_WOODEN_DOG
    case ATVV_CTL_DSCS: ep = &in.ctl; break;
    case ATVV_AUDIO_DSCS: ep = &in.audio; break;
#endif
    default: return BLE_HS_EDONE;
    }
    if (error->status == 0 && dsc) {
        if (owner != ep->val || dsc->handle <= ep->val || dsc->handle > ep->end) return 0;
        uint16_t *field = NULL;
        if (ble_uuid_cmp(&dsc->uuid.u, &cccd_uuid.u) == 0) field = &ep->cccd;
        else if (ble_uuid_cmp(&dsc->uuid.u, &ref_uuid.u) == 0) field = &ep->ref;
        if (field && *field) {
            if (stage == HID_DSCS) end_hid(BLE_HS_EBADDATA);
#ifndef FLASHDUCK_WOODEN_DOG
            else atvv_failed(BLE_HS_EBADDATA);
#endif
            return BLE_HS_EDONE;
        }
        if (field) *field = dsc->handle;
        return 0;
    }
    const bool done = error->status == BLE_HS_EDONE;
    if (stage == HID_DSCS) {
        if (!done) end_hid(error->status);
        else if (ep->ref) {
            in.stage = HID_REF;
            const int rc = ble_gattc_read(conn, ep->ref, ref_read, cookie());
            if (rc != 0) end_hid(rc);
        } else next_report();
#ifndef FLASHDUCK_WOODEN_DOG
    } else if (!done || !ep->cccd) atvv_failed(done ? BLE_HS_ENOENT : error->status);
    else {
        in.stage = stage == ATVV_CTL_DSCS ? ATVV_CTL_SUB : ATVV_AUDIO_SUB;
        subscribe(ep);
#endif
    }
    return BLE_HS_EDONE;
}

static void read_descriptors(endpoint_t *ep)
{
    const int rc = ep->end > ep->val ? ble_gattc_disc_all_dscs(in.conn, ep->val, ep->end,
                                      descriptor_found, cookie()) : BLE_HS_ENOENT;
    if (rc != 0) {
        if (in.stage == HID_DSCS) end_hid(rc);
#ifndef FLASHDUCK_WOODEN_DOG
        else atvv_failed(rc);
#endif
    }
}

static void next_report(void)
{
    while (in.report_index < in.reports_count) {
        endpoint_t *ep = &in.reports[in.report_index++];
        if (ep->end <= ep->val) continue;
        in.stage = HID_DSCS;
        read_descriptors(ep);
        return;
    }
    if (in.report_matches == 1 && in.key.cccd && (in.key.props & CC_SUB_PROPS)) {
        in.stage = HID_SUB;
        subscribe(&in.key);
    } else end_hid(BLE_HS_ENOENT);
}

#ifndef FLASHDUCK_WOODEN_DOG
static int caps_write_done(uint16_t conn, const struct ble_gatt_error *error,
                           struct ble_gatt_attr *attr, void *arg)
{
    (void)attr;
    if (current(conn, arg) && (in.stage == ATVV_CAPS || in.stage == ATVV_READY) && error->status != 0)
        atvv_failed(error->status);
    return 0;
}

static void request_caps(void)
{
    in.stage = ATVV_CAPS;
    if (!deadline_ready || !arm_deadline(CC_CAPS_MS)) {
        atvv_failed(BLE_HS_EUNKNOWN);
        return;
    }
    const int rc = (in.tx.props & BLE_GATT_CHR_PROP_WRITE) ?
        ble_gattc_write_flat(in.conn, in.tx.val, direct_chromecast_atvv_get_caps,
                            DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE, caps_write_done, cookie()) :
        ble_gattc_write_no_rsp_flat(in.conn, in.tx.val, direct_chromecast_atvv_get_caps,
                                   DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE);
    if (rc != 0) atvv_failed(rc);
}

#endif

static int subscription_written(uint16_t conn, const struct ble_gatt_error *error,
                                struct ble_gatt_attr *attr, void *arg)
{
    (void)attr;
    if (!current(conn, arg)) return 0;
    switch (in.stage) {
    case HID_SUB:
        if (error->status != 0) end_hid(error->status);
        else {
            in.key_ready = true;
            ESP_LOGI(TAG, "Chromecast HID direction reports ready (waiting for neutral)");
#ifdef FLASHDUCK_WOODEN_DOG
            dog_motor_link_ready();
#else
            discover_atvv();
#endif
        }
        break;
#ifndef FLASHDUCK_WOODEN_DOG
    case ATVV_CTL_SUB:
        if (error->status != 0) atvv_failed(error->status);
        else {
            in.stage = ATVV_AUDIO_DSCS;
            read_descriptors(&in.audio);
        }
        break;
    case ATVV_AUDIO_SUB:
        if (error->status != 0) atvv_failed(error->status);
        else request_caps();
        break;
#endif
    default: break;
    }
    return 0;
}

static uint8_t subscribe_value(const endpoint_t *ep)
{
    return (ep->props & BLE_GATT_CHR_PROP_NOTIFY) ? 1 : 2;
}

static void subscribe(endpoint_t *ep)
{
    const uint8_t value[] = {subscribe_value(ep), 0};
    const int rc = ble_gattc_write_flat(in.conn, ep->cccd, value, sizeof(value), subscription_written, cookie());
    if (rc == 0) return;
    if (in.stage == HID_SUB) end_hid(rc);
#ifndef FLASHDUCK_WOODEN_DOG
    else atvv_failed(rc);
#endif
}

static int characteristic_found(uint16_t conn, const struct ble_gatt_error *error,
                                const struct ble_gatt_chr *chr, void *arg)
{
#ifdef FLASHDUCK_WOODEN_DOG
    if (!current(conn, arg) || in.stage != HID_CHRS) return BLE_HS_EDONE;
#else
    if (!current(conn, arg) || (in.stage != HID_CHRS && in.stage != ATVV_CHRS)) return BLE_HS_EDONE;
#endif
    const bool hid = in.stage == HID_CHRS;
    if (error->status == BLE_HS_EDONE) {
        if (hid) next_report();
#ifndef FLASHDUCK_WOODEN_DOG
        else if (in.tx.val && (in.tx.props & (BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP)) &&
                 in.ctl.val && (in.ctl.props & CC_SUB_PROPS) && in.audio.val && (in.audio.props & CC_SUB_PROPS)) {
            in.stage = ATVV_CTL_DSCS;
            read_descriptors(&in.ctl);
        } else atvv_failed(BLE_HS_ENOENT);
#endif
        return BLE_HS_EDONE;
    }
    int status = error->status;
    const uint16_t start = hid ? in.hid_start : in.svc_start;
    const uint16_t end = hid ? in.hid_end : in.svc_end;
    if (status == 0) {
        if (!chr || chr->def_handle <= start || chr->def_handle <= in.last_decl ||
            chr->def_handle >= chr->val_handle || chr->val_handle > end ||
            (in.last && chr->def_handle <= in.last->val)) status = BLE_HS_EBADDATA;
        else {
            if (in.last) in.last->end = chr->def_handle - 1u;
            in.last_decl = chr->def_handle;
            endpoint_t *ep = NULL;
            if (hid && ble_uuid_cmp(&chr->uuid.u, &hid_report.u) == 0) {
                if (in.reports_count == CC_MAX_REPORTS) status = BLE_HS_EBADDATA;
                else ep = &in.reports[in.reports_count++];
#ifndef FLASHDUCK_WOODEN_DOG
            } else if (!hid) {
                if (ble_uuid_cmp(&chr->uuid.u, &atvv_tx.u) == 0) ep = &in.tx;
                else if (ble_uuid_cmp(&chr->uuid.u, &atvv_ctl.u) == 0) ep = &in.ctl;
                else if (ble_uuid_cmp(&chr->uuid.u, &atvv_audio.u) == 0) ep = &in.audio;
#endif
            }
            if (ep && ep->val) status = BLE_HS_EBADDATA;
            if (status == 0) {
                if (ep) *ep = (endpoint_t){.val = chr->val_handle, .end = end, .props = chr->properties};
                in.last = ep;
                return 0;
            }
        }
    }
    if (hid) end_hid(status);
#ifndef FLASHDUCK_WOODEN_DOG
    else atvv_failed(status);
#endif
    return BLE_HS_EDONE;
}

#ifndef FLASHDUCK_WOODEN_DOG
static int atvv_found(uint16_t conn, const struct ble_gatt_error *error,
                      const struct ble_gatt_svc *service, void *arg)
{
    if (!current(conn, arg) || in.stage != ATVV_SERVICE) return BLE_HS_EDONE;
    if (error->status == 0 && service) {
        if (!service->start_handle || service->start_handle >= service->end_handle || in.svc_start ||
            ble_uuid_cmp(&service->uuid.u, &atvv_service.u) != 0) {
            atvv_failed(BLE_HS_EBADDATA);
            return BLE_HS_EDONE;
        }
        in.svc_start = service->start_handle;
        in.svc_end = service->end_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && in.svc_start) {
        in.stage = ATVV_CHRS;
        in.last = NULL;
        in.last_decl = 0;
        const int rc = ble_gattc_disc_all_chrs(conn, in.svc_start, in.svc_end, characteristic_found, cookie());
        if (rc != 0) atvv_failed(rc);
    } else atvv_failed(error->status == BLE_HS_EDONE ? BLE_HS_ENOENT : error->status);
    return BLE_HS_EDONE;
}

static void discover_atvv(void)
{
    in.stage = ATVV_SERVICE;
    const int rc = ble_gattc_disc_svc_by_uuid(in.conn, &atvv_service.u, atvv_found, cookie());
    if (rc != 0) atvv_failed(rc);
}

#endif

static int pnp_read(uint16_t conn, const struct ble_gatt_error *error,
                    struct ble_gatt_attr *attr, void *arg)
{
    if (!current(conn, arg) || in.stage != HID_PNP) return BLE_HS_EDONE;
    if (error->status == 0) {
        /* Exact G9N9N clone variant: shared VID/PID alone does not identify
         * the report format. PnP is a compatibility check, not authentication. */
        const uint8_t model[] = {0xd1, 0x18, 0x50, 0x94, 0x1b, 0x01};
        uint8_t pnp[1 + sizeof(model)];
        if (!in.matching_pnp && attr && attr->handle && get_attr(attr, attr->handle, pnp, sizeof(pnp)) &&
            (pnp[0] == 1 || pnp[0] == 2) && memcmp(pnp + 1, model, sizeof(model)) == 0) {
            in.matching_pnp = true;
            return 0;
        }
        end_hid(BLE_HS_ENOTSUP);
    } else if (error->status == BLE_HS_EDONE && in.matching_pnp) {
        in.stage = HID_CHRS;
        const int rc = ble_gattc_disc_all_chrs(conn, in.hid_start, in.hid_end, characteristic_found, cookie());
        if (rc != 0) end_hid(rc);
    } else end_hid(error->status);
    return BLE_HS_EDONE;
}

static int mtu_done(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg)
{
    (void)error;
    (void)mtu;
    if (!current(conn, arg) || in.stage != INPUT_MTU) return 0;
    in.stage = HID_PNP;
    const int rc = ble_gattc_read_by_uuid(conn, 1, UINT16_MAX, &pnp_id.u, pnp_read, cookie());
    if (rc != 0) end_hid(rc);
    return 0;
}

void direct_cc_input_start(uint16_t conn, uint16_t hid_start, uint16_t hid_end,
                           bool (*trusted)(uint16_t))
{
    direct_cc_input_reset();
    in.conn = conn;
    in.trusted = trusted;
    if (!input_link(conn) || !hid_start || hid_start >= hid_end) return;
    in.hid_start = hid_start;
    in.hid_end = hid_end;
    in.stage = INPUT_MTU;
    if (ble_gattc_exchange_mtu(conn, mtu_done, cookie()) != 0) (void)mtu_done(conn, NULL, 0, cookie());
}

#ifndef FLASHDUCK_WOODEN_DOG
static void start_capture(void)
{
    if (in.ignore_until_stop || !direct_turn_begin_remote_capture()) return;
    in.wav = heap_caps_malloc(DUCK_ASR_WAV_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!in.wav || !direct_chromecast_atvv_begin(&in.decoder, in.wav, DUCK_ASR_WAV_SIZE, in.frame_bytes) ||
        !arm_deadline(CC_CAPTURE_MS)) {
        capture_end(false);
        (void)direct_turn_end_remote_capture(NULL);
        in.ignore_until_stop = true;
        return;
    }
    ESP_LOGI(TAG, "Chromecast remote microphone recording");
}

static void control_input(const uint8_t *buf, size_t len)
{
    const direct_chromecast_atvv_event_t ev = direct_chromecast_atvv_parse(buf, len);
    if (in.stage == ATVV_CAPS) {
        if (ev.kind != DIRECT_CHROMECAST_ATVV_CAPS) return;
        if ((ev.version >> 8) != (DIRECT_CHROMECAST_ATVV_VERSION_1_0 >> 8) ||
            !(ev.codecs & DIRECT_CHROMECAST_ATVV_CODEC_IMA_16K) || !ev.frame_bytes ||
            ev.frame_bytes > DIRECT_CHROMECAST_ATVV_MAX_FRAME_BYTES) {
            atvv_failed(BLE_HS_ENOTSUP);
            return;
        }
        ble_npl_callout_stop(&deadline);
        in.until_us = 0;
        in.frame_bytes = ev.frame_bytes;
        in.stage = ATVV_READY;
        ESP_LOGI(TAG, "Chromecast ATVV ready (v%04x, %u-byte frames)", ev.version, ev.frame_bytes);
        return;
    }
    switch (ev.kind) {
    case DIRECT_CHROMECAST_ATVV_START: {
        const bool physical = ev.trigger == DIRECT_CHROMECAST_ATVV_TRIGGER_PHYSICAL &&
                              ev.codec == DIRECT_CHROMECAST_ATVV_CODEC_IMA_16K;
        if (in.ignore_until_stop) break;
        if (physical) {
            stop_drive();
            if (direct_tts_interrupt_reply_pcm()) {
                atomic_store(&key_feedback, 0);
                in.ignore_until_stop = true;
                break;
            }
            show_key(FEEDBACK_VOICE, esp_timer_get_time());
        }
        if (in.wav) {
            capture_end(false); /* Never mix sessions from two STARTs. */
            in.ignore_until_stop = true;
        } else if (physical) start_capture();
        break;
    }
    case DIRECT_CHROMECAST_ATVV_STOP:
        capture_end(true);
        in.ignore_until_stop = false;
        break;
    case DIRECT_CHROMECAST_ATVV_SYNC:
        if (in.wav) direct_chromecast_atvv_sync(&in.decoder, ev.predictor, ev.index);
        break;
    case DIRECT_CHROMECAST_ATVV_REFUSED:
    case DIRECT_CHROMECAST_ATVV_MALFORMED:
        if (in.wav) {
            capture_end(false);
            in.ignore_until_stop = true;
        }
        break;
    default: break; /* SEARCH alone is not a confirmed physical press. */
    }
}

#endif

static bool endpoint_matches(const endpoint_t *ep, uint16_t attr, bool indication)
{
    return attr && attr == ep->val && indication == (subscribe_value(ep) == 2);
}

void direct_cc_input_receive(uint16_t conn, uint16_t attr, bool indication, const struct os_mbuf *payload)
{
    if (!payload || !input_link(conn)) {
#ifndef FLASHDUCK_WOODEN_DOG
        if (conn == in.conn) {
            stop_drive();
            in.key_neutral = false;
            in.keys = (direct_cc_keys_t){0};
        }
#endif
        return;
    }
    const size_t len = OS_MBUF_PKTLEN(payload);
#ifdef FLASHDUCK_WOODEN_DOG
    if (in.key_ready && endpoint_matches(&in.key, attr, indication)) {
        uint8_t value[2];
        if (len == sizeof(value) && os_mbuf_copydata(payload, 0, len, value) == 0)
            dog_motor_hid_report(value, len);
        else dog_motor_link_lost();
    }
#else
    if (!len && attr != in.key.val) return;
    if (in.stage == ATVV_CAPS && esp_timer_get_time() >= in.until_us) atvv_failed(BLE_HS_ETIMEOUT);
    if (in.wav && (esp_timer_get_time() >= in.until_us || !direct_turn_remote_capture_active())) {
        capture_end(false);
        in.ignore_until_stop = true;
    }
    if (in.key_ready && endpoint_matches(&in.key, attr, indication)) {
        uint8_t buf[2];
        if (len != sizeof(buf) || os_mbuf_copydata(payload, 0, len, buf) != 0) {
            stop_drive(); /* A malformed report is not a release. */
            return;
        }
        const direct_cc_key_t report_key = direct_cc_key_usage(buf);
        if (in.drive_key != DIRECT_CC_KEY_NONE &&
            (report_key == DIRECT_CC_KEY_NONE || report_key == DIRECT_CC_KEY_OTHER)) {
            stop_drive(); /* Release: keep the old held identity until re-press. */
        } else if (in.drive_key != DIRECT_CC_KEY_NONE && report_key != DIRECT_CC_KEY_NONE &&
                   report_key != in.drive_key) {
            stop_drive(); /* Rollover: never reverse directly or treat it as a new press. */
            in.keys.held = true;
        }
        /* Do not treat an initial held-key snapshot as a new press. */
        if (!in.key_neutral) {
            if (buf[0] == 0 && buf[1] == 0) in.key_neutral = true;
            return;
        }
        const direct_cc_key_t key = direct_cc_keys_input(&in.keys, buf, len);
        if (key != DIRECT_CC_KEY_NONE) {
            if (direct_tts_interrupt_reply_pcm()) {
                atomic_store(&key_feedback, 0);
                return;
            }
            const int64_t now = esp_timer_get_time();
            if (key != DIRECT_CC_KEY_OTHER)
                show_key(key == DIRECT_CC_KEY_UP ? FEEDBACK_UP : key == DIRECT_CC_KEY_DOWN ? FEEDBACK_DOWN :
                         key == DIRECT_CC_KEY_LEFT ? FEEDBACK_LEFT : key == DIRECT_CC_KEY_RIGHT ? FEEDBACK_RIGHT :
                         FEEDBACK_BACK, now);
            if (key == DIRECT_CC_KEY_OTHER) return;
            if (key == DIRECT_CC_KEY_BACK) {
                (void)direct_turn_offer_remote_replay();
                return;
            }
            const bool drive = key == DIRECT_CC_KEY_UP || key == DIRECT_CC_KEY_DOWN ||
                               key == DIRECT_CC_KEY_LEFT || key == DIRECT_CC_KEY_RIGHT;
            const direct_drive_t drive_command =
                key == DIRECT_CC_KEY_UP ? DIRECT_DRIVE_FORWARD :
                key == DIRECT_CC_KEY_DOWN ? DIRECT_DRIVE_BACKWARD :
                key == DIRECT_CC_KEY_LEFT ? DIRECT_DRIVE_LEFT : DIRECT_DRIVE_RIGHT;
            const direct_drive_result_t drive_result = drive ? direct_app_remote_drive(drive_command) : DIRECT_DRIVE_REJECTED;
            if (drive && drive_result == DIRECT_DRIVE_ACCEPTED) in.drive_key = key;
            if (now >= in.key_log_after) {
                in.key_log_after = now + CC_KEY_LOG_GAP_US;
                ESP_LOGI(TAG, "Chromecast direction: %s (%s)",
                         key == DIRECT_CC_KEY_UP ? "up/forward" :
                         key == DIRECT_CC_KEY_DOWN ? "down/backward" :
                         key == DIRECT_CC_KEY_LEFT ? "left/turn-left" : "right/turn-right",
                         drive_result == DIRECT_DRIVE_ACCEPTED ? "drive admitted" :
                         drive_result == DIRECT_DRIVE_DISABLED ? "drive disabled" : "drive not admitted");
            }
        }
    } else if ((in.stage == ATVV_CAPS || in.stage == ATVV_READY) && endpoint_matches(&in.ctl, attr, indication)) {
        uint8_t buf[32];
        if (len <= sizeof(buf) && os_mbuf_copydata(payload, 0, len, buf) == 0) control_input(buf, len);
        else if (in.wav) {
            capture_end(false);
            in.ignore_until_stop = true;
        }
    } else if (in.stage == ATVV_READY && in.wav && endpoint_matches(&in.audio, attr, indication) &&
               direct_chromecast_atvv_samples(&in.decoder) < DUCK_ASR_SAMPLES) {
        uint8_t buf[DIRECT_CHROMECAST_ATVV_MAX_FRAME_BYTES];
        if (len <= sizeof(buf) && os_mbuf_copydata(payload, 0, len, buf) == 0)
            (void)direct_chromecast_atvv_feed(&in.decoder, buf, len);
        else {
            capture_end(false);
            in.ignore_until_stop = true;
        }
    }
#endif
}
