#!/usr/bin/env python3
"""Run the Chromecast HID/ATVV input consumer against an asynchronous fake NimBLE host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'

FAKES = r'''
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BLE_UUID_TYPE_16 = 16, BLE_UUID_TYPE_128 = 128 };
typedef struct { uint8_t type; } ble_uuid_t;
typedef struct { ble_uuid_t u; uint16_t value; } ble_uuid16_t;
typedef struct { ble_uuid_t u; uint8_t value[16]; } ble_uuid128_t;
typedef union { ble_uuid_t u; ble_uuid16_t u16; ble_uuid128_t u128; } ble_uuid_any_t;
#define BLE_UUID16_INIT(v) { {BLE_UUID_TYPE_16}, (v) }
#define BLE_UUID128_INIT(...) { {BLE_UUID_TYPE_128}, {__VA_ARGS__} }
int ble_uuid_cmp(const ble_uuid_t *, const ble_uuid_t *);

enum { BLE_HS_ENOENT = 1, BLE_HS_EDONE, BLE_HS_EBADDATA, BLE_HS_EUNKNOWN,
       BLE_HS_ETIMEOUT, BLE_HS_ENOTSUP };
enum { BLE_GATT_CHR_PROP_WRITE_NO_RSP = 4, BLE_GATT_CHR_PROP_WRITE = 8,
       BLE_GATT_CHR_PROP_NOTIFY = 16, BLE_GATT_CHR_PROP_INDICATE = 32 };
struct os_mbuf { const uint8_t *data; size_t len; const struct os_mbuf *next; };
size_t fake_mbuf_len(const struct os_mbuf *);
#define OS_MBUF_PKTLEN(m) fake_mbuf_len(m)
int os_mbuf_copydata(const struct os_mbuf *, int, int, void *);
struct ble_gatt_error { int status; };
struct ble_gatt_chr { uint16_t def_handle, val_handle; uint8_t properties; ble_uuid_any_t uuid; };
struct ble_gatt_dsc { uint16_t handle; ble_uuid_any_t uuid; };
struct ble_gatt_svc { uint16_t start_handle, end_handle; ble_uuid_any_t uuid; };
struct ble_gatt_attr { uint16_t handle; struct os_mbuf *om; };
typedef int (*mtu_cb)(uint16_t, const struct ble_gatt_error *, uint16_t, void *);
typedef int (*chr_cb)(uint16_t, const struct ble_gatt_error *, const struct ble_gatt_chr *, void *);
typedef int (*dsc_cb)(uint16_t, const struct ble_gatt_error *, uint16_t, const struct ble_gatt_dsc *, void *);
typedef int (*svc_cb)(uint16_t, const struct ble_gatt_error *, const struct ble_gatt_svc *, void *);
typedef int (*attr_cb)(uint16_t, const struct ble_gatt_error *, struct ble_gatt_attr *, void *);
int ble_gattc_exchange_mtu(uint16_t, mtu_cb, void *);
int ble_gattc_disc_all_chrs(uint16_t, uint16_t, uint16_t, chr_cb, void *);
int ble_gattc_disc_all_dscs(uint16_t, uint16_t, uint16_t, dsc_cb, void *);
int ble_gattc_disc_svc_by_uuid(uint16_t, const ble_uuid_t *, svc_cb, void *);
int ble_gattc_read(uint16_t, uint16_t, attr_cb, void *);
int ble_gattc_read_by_uuid(uint16_t, uint16_t, uint16_t, const ble_uuid_t *, attr_cb, void *);
int ble_gattc_write_flat(uint16_t, uint16_t, const void *, uint16_t, attr_cb, void *);
int ble_gattc_write_no_rsp_flat(uint16_t, uint16_t, const void *, uint16_t);

struct ble_npl_event { int unused; };
struct ble_npl_eventq { int unused; };
struct ble_npl_callout { void (*cb)(struct ble_npl_event *); uint32_t ms; };
struct ble_npl_eventq *nimble_port_get_dflt_eventq(void);
int ble_npl_callout_init(struct ble_npl_callout *, struct ble_npl_eventq *,
                          void (*)(struct ble_npl_event *), void *);
int ble_npl_callout_reset(struct ble_npl_callout *, uint32_t);
void ble_npl_callout_stop(struct ble_npl_callout *);
#define ble_npl_time_ms_to_ticks32(ms) (ms)
int64_t esp_timer_get_time(void);

#define MALLOC_CAP_SPIRAM 1u
#define MALLOC_CAP_8BIT 2u
void *heap_caps_malloc(size_t, uint32_t);
void fake_log(const char *, const char *, ...);
#define ESP_LOGI(...) fake_log(__VA_ARGS__)
#define ESP_LOGW(...) fake_log(__VA_ARGS__)
'''

HARNESS = r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "fake.h"
#include "direct_asr_wire.h"
#include "direct_app.h"
#include "direct_chromecast_input.h"
#include "direct_motion.h"
#include "direct_turn.h"

#define UUID16(v) { .u16 = BLE_UUID16_INIT(v) }
#define UUID128(n) { .u128 = BLE_UUID128_INIT(0x64,0xb6,0x17,0xf6,1,0xaf,0x7d,0xbc, \
                                             5,0x4f,0x21,0x5a,(n),0,0x5e,0xab) }
enum { PEER = 7, OTHER = 8, HID_FIRST = 10, HID_LAST = 29, KEY = 17, TX = 42, AUDIO = 45, CTL = 49 };
enum { NONE, MTU, PNP, CHARACTERS, DESCRIPTORS, SERVICE, READ, WRITE };
static struct job {
    int kind;
    uint16_t first, last, len;
    void *arg;
    uint8_t bytes[6];
    mtu_cb mtu;
    chr_cb chr;
    dsc_cb dsc;
    svc_cb svc;
    attr_cb attr;
} pending;
static const struct ble_gatt_error ok = {0}, done = {BLE_HS_EDONE};
static struct ble_npl_callout *timer;
static int64_t now;
static bool trust = true, deny_begin, reject_handoff, reserved;
static unsigned drive_attempts, movements, begins, cancels, submitted, wiped, no_rsp;
static uint8_t *allocation, *handed;

/* Fake hardware only. The HID dispatch calls production motion admission. */
static direct_mode_t mode = DIRECT_AI;
static bool armed = true, busy, fault, locked, boot_down;
static const int motion_task = 1;
static const direct_calibration_t test_calibration = { .center_us = 1500, .left_us = 1600, .right_us = 1400 };
static const direct_leg_calibration_t test_legs = {{
    { .center_us = 1500, .zero_us = 500, .full_us = 2500 },
    { .center_us = 1500, .zero_us = 500, .full_us = 2500 },
    { .center_us = 1500, .zero_us = 500, .full_us = 2500 },
    { .center_us = 1500, .zero_us = 500, .full_us = 2500 },
}};
static direct_calibration_t calibration;
static direct_leg_calibration_t leg_calibration;
static uint16_t target_pulse;
static uint8_t motion_plan[DIRECT_REMOTE_PLAN_MAX], motion_plan_count, motion_plan_index;
static void state_lock(void) { assert(!locked); locked = true; }
static void state_unlock(void) { assert(locked); locked = false; }
static int gpio_get_level(int pin) { assert(locked && pin == 0); return !boot_down; }
static void xTaskNotifyGive(int task)
{
    assert(task == motion_task && busy && !locked);
    ++movements;
}
#define GPIO_NUM_0 0
static uint64_t now_ms(void) { return (uint64_t)now / 1000; }
#define direct_app_remote_drive production_direct_app_remote_drive
#define direct_app_remote_chromecast_stop production_direct_app_remote_chromecast_stop
#include "admission.inc"
#undef direct_app_remote_drive
#undef direct_app_remote_chromecast_stop
direct_drive_result_t direct_app_remote_drive(direct_drive_t command)
{
    if (command != DIRECT_DRIVE_STOP) ++drive_attempts;
    return production_direct_app_remote_drive(command);
}
void direct_app_remote_chromecast_stop(void)
{
    production_direct_app_remote_chromecast_stop();
}
static void acknowledge_drive(void)
{
    assert(busy && drive.active != DIRECT_DRIVE_STOP);
    drive.active = DIRECT_DRIVE_STOP;
    drive.stop_requested = false;
    drive.restart_after_ms = now_ms();
    busy = false;
}
static void watchdog(void)
{
    state_lock();
    drive_watchdog_locked(now_ms(), boot_down);
    state_unlock();
}

static bool trusted(uint16_t conn) { return trust && conn == PEER; }
static struct job *enqueue(int kind, uint16_t conn, uint16_t first, uint16_t last, void *arg)
{
    assert(pending.kind == NONE && conn == PEER && trusted(conn));
    pending = (struct job){.kind = kind, .first = first, .last = last, .arg = arg};
    return &pending;
}
static struct job take(int kind, uint16_t first, uint16_t last)
{
    assert(pending.kind == kind && pending.first == first && pending.last == last);
    const struct job result = pending;
    pending = (struct job){0};
    return result;
}
int ble_uuid_cmp(const ble_uuid_t *a, const ble_uuid_t *b)
{
    if (a->type != b->type) return 1;
    if (a->type == BLE_UUID_TYPE_16) return ((const ble_uuid16_t *)a)->value != ((const ble_uuid16_t *)b)->value;
    assert(a->type == BLE_UUID_TYPE_128);
    return memcmp(((const ble_uuid128_t *)a)->value, ((const ble_uuid128_t *)b)->value, 16);
}
int ble_gattc_exchange_mtu(uint16_t c, mtu_cb cb, void *arg)
{ enqueue(MTU, c, 0, 0, arg)->mtu = cb; return 0; }
int ble_gattc_disc_all_chrs(uint16_t c, uint16_t start, uint16_t end, chr_cb cb, void *arg)
{ enqueue(CHARACTERS, c, start, end, arg)->chr = cb; return 0; }
int ble_gattc_disc_all_dscs(uint16_t c, uint16_t start, uint16_t end, dsc_cb cb, void *arg)
{ enqueue(DESCRIPTORS, c, start, end, arg)->dsc = cb; return 0; }
int ble_gattc_disc_svc_by_uuid(uint16_t c, const ble_uuid_t *uuid, svc_cb cb, void *arg)
{
    const ble_uuid_any_t expected = UUID128(1);
    assert(!ble_uuid_cmp(uuid, &expected.u));
    enqueue(SERVICE, c, 0, 0, arg)->svc = cb;
    return 0;
}
int ble_gattc_read(uint16_t c, uint16_t handle, attr_cb cb, void *arg)
{ enqueue(READ, c, handle, 0, arg)->attr = cb; return 0; }
int ble_gattc_read_by_uuid(uint16_t c, uint16_t first, uint16_t last,
                          const ble_uuid_t *uuid, attr_cb cb, void *arg)
{
    const ble_uuid_any_t pnp = UUID16(0x2a50);
    assert(!ble_uuid_cmp(uuid, &pnp.u));
    enqueue(PNP, c, first, last, arg)->attr = cb;
    return 0;
}
int ble_gattc_write_flat(uint16_t c, uint16_t handle, const void *data, uint16_t len, attr_cb cb, void *arg)
{
    struct job *j = enqueue(WRITE, c, handle, 0, arg);
    assert(len <= sizeof j->bytes);
    memcpy(j->bytes, data, len);
    j->len = len;
    j->attr = cb;
    return 0;
}
int ble_gattc_write_no_rsp_flat(uint16_t c, uint16_t handle, const void *data, uint16_t len)
{
    const uint8_t get_caps[] = {0x0a, 1, 0, 0, 3, 3};
    assert(c == PEER && handle == TX && len == sizeof get_caps && !memcmp(data, get_caps, len));
    assert(pending.kind == NONE);
    ++no_rsp;
    return 0;
}
size_t fake_mbuf_len(const struct os_mbuf *m)
{
    size_t len = 0;
    for (; m; m = m->next) len += m->len;
    return len;
}
int os_mbuf_copydata(const struct os_mbuf *m, int off, int len, void *dst)
{
    assert(off == 0 && len >= 0);
    uint8_t *out = dst;
    size_t remain = (size_t)len;
    for (; m && remain; m = m->next) {
        const size_t n = remain < m->len ? remain : m->len;
        memcpy(out, m->data, n);
        out += n;
        remain -= n;
    }
    return remain != 0;
}
struct ble_npl_eventq *nimble_port_get_dflt_eventq(void) { return NULL; }
int ble_npl_callout_init(struct ble_npl_callout *c, struct ble_npl_eventq *q,
                          void (*cb)(struct ble_npl_event *), void *arg)
{ (void)q; assert(!arg && !timer); timer = c; c->cb = cb; return 0; }
int ble_npl_callout_reset(struct ble_npl_callout *c, uint32_t ms)
{ assert(c == timer && ms); c->ms = ms; return 0; }
void ble_npl_callout_stop(struct ble_npl_callout *c) { assert(c == timer); c->ms = 0; }
int64_t esp_timer_get_time(void) { return now; }
static void deliver_timeout(void)
{
    timer->ms = 0;
    struct ble_npl_event ev = {0};
    timer->cb(&ev);
}
static void expire(uint32_t ms)
{
    assert(timer->ms == ms);
    now += 1000 * (int64_t)ms;
    deliver_timeout();
}
void *heap_caps_malloc(size_t n, uint32_t caps)
{
    assert(reserved && !allocation && n == DUCK_ASR_WAV_SIZE);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    allocation = malloc(n);
    assert(allocation);
    memset(allocation, 0xa5, n);
    return allocation;
}
/* Only the production consumer's free is redirected to check discard privacy. */
void fake_free(void *ptr)
{
    assert(ptr && ptr == allocation && ptr != handed);
    for (size_t i = 0; i < DUCK_ASR_WAV_SIZE; ++i) assert(allocation[i] == 0);
    free(allocation);
    allocation = NULL;
    ++wiped;
}
void fake_log(const char *tag, const char *fmt, ...) { (void)tag; (void)fmt; }
static bool reply_active;
static unsigned interrupts, replays;
bool direct_tts_interrupt_reply_pcm(void)
{
    if (!reply_active) return false;
    ++interrupts;
    return true;
}
bool direct_turn_offer_remote_replay(void) { ++replays; return true; }
bool direct_turn_begin_remote_capture(void)
{
    ++begins;
    if (reserved || handed || deny_begin) return false;
    return reserved = true;
}
bool direct_turn_end_remote_capture(uint8_t *wav)
{
    if (!reserved) return false;
    if (wav) {
        assert(wav == allocation && !handed);
        if (reject_handoff) return false;
        handed = wav;
        allocation = NULL;
        ++submitted;
    } else ++cancels;
    reserved = false;
    return true;
}
bool direct_turn_remote_capture_active(void) { return reserved; }

static void characteristics(uint16_t first, uint16_t last, const struct ble_gatt_chr *items, size_t n)
{
    const struct job j = take(CHARACTERS, first, last);
    for (size_t i = 0; i < n; ++i) assert(j.chr(PEER, &ok, &items[i], j.arg) == 0);
    assert(j.chr(PEER, &done, NULL, j.arg) == BLE_HS_EDONE);
}
static void descriptors(uint16_t owner, uint16_t last, uint16_t cccd, uint16_t ref)
{
    const struct job j = take(DESCRIPTORS, owner, last);
    const struct ble_gatt_dsc wrong = {cccd, UUID16(0x2902)};
    assert(j.dsc(PEER, &ok, owner - 1, &wrong, j.arg) == 0);
    assert(j.dsc(PEER, &ok, owner, &wrong, j.arg) == 0);
    if (ref) {
        const struct ble_gatt_dsc item = {ref, UUID16(0x2908)};
        assert(j.dsc(PEER, &ok, owner, &item, j.arg) == 0);
    }
    assert(j.dsc(PEER, &done, owner, NULL, j.arg) == BLE_HS_EDONE);
}
static void read_value(uint16_t requested, uint16_t reported, const uint8_t *bytes, size_t len)
{
    const struct job j = take(READ, requested, 0);
    struct os_mbuf data = {bytes, len, NULL};
    struct ble_gatt_attr value = {reported, &data};
    assert(j.attr(PEER, &ok, &value, j.arg) == 0);
}
static void write_value(uint16_t handle, const uint8_t *bytes, uint16_t len)
{
    const struct job j = take(WRITE, handle, 0);
    assert(j.len == len && !memcmp(bytes, j.bytes, len));
    assert(j.attr(PEER, &ok, NULL, j.arg) == 0);
}
static void receive(uint16_t conn, uint16_t handle, bool indication, const uint8_t *bytes, size_t len)
{
    /* Deliver across an mbuf boundary, as with NimBLE's larger notifications. */
    const size_t head_len = len / 2;
    const struct os_mbuf tail = {bytes + head_len, len - head_len, NULL};
    const struct os_mbuf head = {bytes, head_len, &tail};
    direct_cc_input_receive(conn, handle, indication, &head);
}
#define RX(c,h,i,...) receive(c,h,i,(const uint8_t[]){__VA_ARGS__},sizeof((const uint8_t[]){__VA_ARGS__}))
#define CCCD(h,v) write_value(h,(const uint8_t[]){v,0},2)
#define START() RX(PEER, CTL, true, 4,3,2,0x17)
#define STOP() RX(PEER, CTL, true, 0,2)

static void hids(void)
{
    const struct ble_gatt_chr hid[] = {
        {11, 12, BLE_GATT_CHR_PROP_NOTIFY, UUID16(0x2a4d)},
        {16, KEY, BLE_GATT_CHR_PROP_NOTIFY, UUID16(0x2a4d)},
        {21, 22, 0, UUID16(0x2a4b)},
    };
    characteristics(HID_FIRST, HID_LAST, hid, sizeof hid / sizeof *hid);
    descriptors(12, 15, 13, 14);
    read_value(14, 14, (const uint8_t[]){1, 1}, 2); /* Input report 1 is not the clone report. */
    descriptors(KEY, 20, 18, 19);
    RX(PEER, KEY, false, 0x44,0); /* Before Read Report Ref. */
    read_value(19, 19, (const uint8_t[]){2, 1}, 2);
    RX(PEER, KEY, false, 0x44,0); /* Before CCCD completes. */
    CCCD(18, 1);
}
static void atvv_setup(bool wnr)
{
    const struct job j = take(SERVICE, 0, 0);
    const struct ble_gatt_svc service = {40, 55, UUID128(1)};
    assert(j.svc(PEER, &ok, &service, j.arg) == 0);
    assert(j.svc(PEER, &done, NULL, j.arg) == BLE_HS_EDONE);
    const struct ble_gatt_chr atvv[] = {
        {41, TX, wnr ? BLE_GATT_CHR_PROP_WRITE_NO_RSP : BLE_GATT_CHR_PROP_WRITE, UUID128(2)},
        {44, AUDIO, BLE_GATT_CHR_PROP_NOTIFY, UUID128(3)},
        {48, CTL, BLE_GATT_CHR_PROP_INDICATE, UUID128(4)},
        {52, 53, 0, UUID16(0x2a4b)},
    };
    characteristics(40, 55, atvv, sizeof atvv / sizeof *atvv);
    descriptors(CTL, 51, 50, 0);
    CCCD(50, 2);
    descriptors(AUDIO, 47, 46, 0);
    START(); /* No START before both CCCDs and capabilities. */
    CCCD(46, 1);
    if (wnr) assert(no_rsp == 1);
    else write_value(TX, (const uint8_t[]){0x0a,1,0,0,3,3}, 6);
    assert(pending.kind == NONE && timer->ms == 4000);
}
static void report_pnp(uint8_t source, uint8_t hid_version, unsigned matches)
{
    const struct job j = take(PNP, 1, UINT16_MAX);
    uint8_t bytes[] = {source, 0xd1, 0x18, 0x50, 0x94, hid_version, 0x01};
    struct os_mbuf data = {bytes, sizeof bytes, NULL};
    struct ble_gatt_attr value = {6, &data};
    (void)j.attr(OTHER, &ok, &value, j.arg);
    assert(pending.kind == NONE);
    for (unsigned i = 0; i < matches; ++i) {
        value.handle = (uint16_t)(6 + i);
        if (j.attr(PEER, &ok, &value, j.arg) != 0) return;
    }
    (void)j.attr(PEER, &done, NULL, j.arg);
}
static void start_mtu(void)
{
    direct_cc_input_start(PEER, HID_FIRST, HID_LAST, trusted);
    const struct job j = take(MTU, 0, 0);
    assert(j.mtu(PEER, &ok, 185, j.arg) == 0);
}
static void audio_bytes(size_t total)
{
    uint8_t frame[128];
    memset(frame, 0x17, sizeof frame);
    while (total) {
        const size_t len = total > sizeof frame ? sizeof frame : total;
        receive(PEER, AUDIO, false, frame, len);
        total -= len;
    }
}
static void check_wav(size_t actual)
{
    assert(handed && !allocation && !reserved && !timer->ms);
    uint8_t header[44];
    duck_asr_wav_header(header);
    assert(!memcmp(header, handed, sizeof header));
    assert(!memcmp(handed + 44, (const uint8_t[]){1,0,12,0}, 4));
    assert(handed[44 + 2 * actual - 2] || handed[44 + 2 * actual - 1]);
    for (size_t i = 44 + 2 * actual; i < DUCK_ASR_WAV_SIZE; ++i) assert(!handed[i]);
    free(handed); /* The fake agent now owns the padded WAV. */
    handed = NULL;
}

int main(void)
{
    calibration = test_calibration;
    direct_cc_input_init();
    trust = false;
    direct_cc_input_start(PEER, HID_FIRST, HID_LAST, trusted);
    assert(pending.kind == NONE);
    trust = true;
    direct_cc_input_start(PEER, HID_FIRST, HID_LAST, trusted);
    const struct job old = take(MTU, 0, 0);
    direct_cc_input_reset();
    direct_cc_input_start(PEER, HID_FIRST, HID_LAST, trusted);
    const struct job fresh = take(MTU, 0, 0);
    assert(old.arg != fresh.arg);
    assert(old.mtu(PEER, &ok, 185, old.arg) == 0 && pending.kind == NONE);
    assert(fresh.mtu(OTHER, &ok, 185, fresh.arg) == 0 && pending.kind == NONE);
    assert(fresh.mtu(PEER, &ok, 185, fresh.arg) == 0);
    report_pnp(2, 0x1b, 1);
    hids();
    assert(!movements && !drive_attempts && drive.active == DIRECT_DRIVE_STOP && !drive.enabled);
    RX(OTHER, KEY, false, 0x44,0);
    RX(PEER, KEY, true, 0x44,0);
    RX(PEER, 12, false, 0x44,0);
    RX(PEER, KEY, false, 2,0x44,0);
    trust = false;
    RX(PEER, KEY, false, 0x44,0);
    trust = true;
    assert(!movements && !drive_attempts);
    RX(PEER, KEY, false, 0x44,0); /* Held snapshot before a valid neutral report. */
    RX(OTHER, KEY, false, 0,0);
    RX(PEER, KEY, true, 0,0);
    RX(PEER, 12, false, 0,0);
    RX(PEER, KEY, false, 0x44,0);
    assert(!movements && !drive_attempts && !direct_cc_input_feedback(now / 1000));
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0); /* Drive is disabled: report the key but never move. */
    assert(drive_attempts == 1 && !movements && !busy && drive.active == DIRECT_DRIVE_STOP);
    assert(!strcmp(direct_cc_input_feedback(now / 1000), "LEFT"));
    assert(direct_app_remote_drive(DIRECT_DRIVE_FORWARD) == DIRECT_DRIVE_DISABLED);

    leg_calibration = test_legs;
    drive.enabled = true; /* Test fixture: calibrated four-leg servos. */
    drive_attempts = 0;
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0); /* Left arrow is turn-left gait, not neck. */
    assert(drive_attempts == 1 && busy && drive.active == DIRECT_DRIVE_LEFT);
    assert(drive.plan.kind == DIRECT_GAIT_TURN && drive.plan.direction == 1);
    assert(drive.plan.steps == 1);
    assert(drive.cutoff_ms == now_ms() + direct_gait_total_ms(&drive.plan));
    assert(!direct_app_remote_move(1)); /* Motion slot is occupied. */
    RX(PEER, KEY, false, 0,0); /* Release requests the stop/home path. */
    assert(drive.stop_requested && drive.active == DIRECT_DRIVE_LEFT);
    acknowledge_drive();
    assert(!busy && drive.active == DIRECT_DRIVE_STOP);

    /* The completion gate still requires a fresh press. */
    drive.restart_after_ms = now_ms() + 250;
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x43,0);
    assert(drive_attempts == 2 && !busy && drive.active == DIRECT_DRIVE_STOP);
    now += INT64_C(250000);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x43,0);
    assert(drive_attempts == 3 && busy && drive.active == DIRECT_DRIVE_BACKWARD);
    assert(drive.plan.kind == DIRECT_GAIT_WALK && drive.plan.direction == -1);
    acknowledge_drive();

    /* Up = forward, right = turn right; both use the same official plan. */
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x42,0);
    assert(drive_attempts == 4 && busy && drive.active == DIRECT_DRIVE_FORWARD);
    assert(drive.plan.kind == DIRECT_GAIT_WALK && drive.plan.direction == 1);
    acknowledge_drive();
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x45,0);
    assert(drive_attempts == 5 && busy && drive.active == DIRECT_DRIVE_RIGHT);
    assert(drive.plan.kind == DIRECT_GAIT_TURN && drive.plan.direction == -1);
    acknowledge_drive();

    /* The absolute cutoff is enforced by the LED/watchdog task, not just by
     * the display task: the first clock tick at the deadline requests stop. */
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x42,0);
    assert(drive_attempts == 6 && busy && drive.active == DIRECT_DRIVE_FORWARD);
    const uint64_t deadline_ms = drive.cutoff_ms;
    now = (int64_t)deadline_ms * 1000 - 1;
    watchdog();
    assert(!drive.stop_requested);
    now = (int64_t)deadline_ms * 1000;
    watchdog();
    assert(drive.stop_requested && drive.active == DIRECT_DRIVE_FORWARD);
    acknowledge_drive();

    /* A truncated release and a denied press both consume a new edge. */
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x43,0);
    assert(drive_attempts == 7 && busy);
    RX(PEER, KEY, false, 0); /* Truncated report: stop path. */
    assert(drive.stop_requested);
    acknowledge_drive();
    RX(PEER, KEY, false, 0,0);
    armed = false;
    RX(PEER, KEY, false, 0x42,0);
    assert(drive_attempts == 8 && !busy && drive.active == DIRECT_DRIVE_STOP);
    armed = true;
    RX(PEER, KEY, false, 0x42,0); /* Unlocking mid-hold cannot admit the denied press. */
    assert(drive_attempts == 8 && !busy);
    RX(PEER, KEY, false, 0,0);
    fault = true;
    RX(PEER, KEY, false, 0x42,0);
    fault = false;
    assert(drive_attempts == 9 && !busy);
    RX(PEER, KEY, false, 0,0);
    busy = true;
    RX(PEER, KEY, false, 0x42,0);
    busy = false;
    assert(drive_attempts == 10 && drive.active == DIRECT_DRIVE_STOP);
    RX(PEER, KEY, false, 0,0);
    mode = DIRECT_AP;
    RX(PEER, KEY, false, 0x42,0);
    mode = DIRECT_AI;
    assert(drive_attempts == 11 && !busy);
    RX(PEER, KEY, false, 0,0);
    boot_down = true;
    RX(PEER, KEY, false, 0x42,0);
    boot_down = false;
    assert(drive_attempts == 12 && !busy);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x42,0);
    assert(drive_attempts == 13 && busy && drive.active == DIRECT_DRIVE_FORWARD);
    boot_down = true;
    watchdog();
    boot_down = false;
    assert(drive.stop_requested);
    acknowledge_drive();
    RX(PEER, KEY, false, 0,0);
    now += INT64_C(1100000);
    assert(!direct_cc_input_feedback(now / 1000));

    atvv_setup(false);
    START();
    RX(OTHER, CTL, true, 0x0b,1,0,2,3,0,247);
    RX(PEER, CTL, false, 0x0b,1,0,2,3,0,247);
    RX(PEER, 50, true, 0x0b,1,0,2,3,0,247);
    assert(timer->ms == 4000 && !begins);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,247);
    assert(!timer->ms);
    RX(PEER, CTL, true, 8); /* Never open a microphone on SEARCH alone. */
    RX(PEER, CTL, true, 4,0,2,0);
    RX(PEER, CTL, true, 4,3,1,0);
    RX(OTHER, CTL, true, 4,3,2,1);
    RX(PEER, AUDIO, true, 4,3,2,1);
    trust = false;
    START();
    trust = true;
    assert(!begins && !direct_cc_input_feedback(now / 1000));

    deny_begin = true;
    START();
    assert(begins == 1 && !reserved && !allocation);
    assert(!strcmp(direct_cc_input_feedback(now / 1000), "VOICE"));
    deny_begin = false;
    STOP();
    START();
    assert(timer->ms == 10000 && reserved);
    audio_bytes(1599); /* 3,198 samples is too short even after flushing the partial frame. */
    RX(OTHER, AUDIO, false, 0x17);
    RX(PEER, AUDIO, true, 0x17);
    RX(PEER, 46, false, 0x17);
    STOP();
    assert(!submitted && cancels == 1 && wiped == 1);
    START();
    deliver_timeout(); /* A queued timeout from the prior clip cannot discard this one. */
    assert(reserved && timer->ms >= 10000);
    audio_bytes(1600); /* Exactly 3,200 samples, with zeros after the final sample. */
    RX(OTHER, CTL, true, 0,2);
    RX(PEER, CTL, false, 0,2);
    RX(PEER, AUDIO, true, 0,2);
    assert(reserved && !submitted);
    STOP();
    assert(submitted == 1);
    audio_bytes(128); /* Late data cannot alter the agent-owned WAV. */
    STOP();
    check_wav(3200);

    START();
    audio_bytes(34000);
    STOP();
    assert(submitted == 2);
    check_wav(DUCK_ASR_SAMPLES);

    START();
    audio_bytes(1600);
    expire(10000);
    assert(!reserved && !allocation && submitted == 2 && wiped == 2);
    START(); /* Ignore another START until a STOP clears the epoch. */
    assert(!reserved);
    STOP();
    START();
    audio_bytes(1600);
    now += INT64_C(10000000); /* Clock gate still applies if the callout has not run. */
    STOP();
    assert(!reserved && submitted == 2 && wiped == 3);

    START();
    audio_bytes(1600);
    START(); /* A conflicting START discards rather than mixing sessions. */
    assert(!reserved && submitted == 2 && wiped == 4);
    STOP();
    reject_handoff = true;
    START();
    audio_bytes(1600);
    STOP();
    assert(!reserved && submitted == 2 && wiped == 5);
    reject_handoff = false;
    START();
    audio_bytes(1600);
    direct_cc_input_reset();
    STOP();
    assert(!reserved && !timer->ms && submitted == 2 && wiped == 6);

    start_mtu();
    report_pnp(1, 0x1b, 1);
    hids();
    atvv_setup(true);
    expire(4000); /* Missing CAPS leaves HID available but cannot arm the microphone. */
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,247);
    START();
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0);
    assert(!reserved && busy && drive.active == DIRECT_DRIVE_LEFT);
    assert(drive.plan.kind == DIRECT_GAIT_TURN && drive.plan.direction == 1);
    acknowledge_drive();

    start_mtu();
    report_pnp(2, 0x10, 1); /* Same VID/PID, but Google HID 0x0110 cannot unlock clone HID. */
    atvv_setup(false);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0);
    assert(!busy && drive.active == DIRECT_DRIVE_STOP);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,160);
    START();
    assert(reserved); /* PnP HID denial is independent of ATVV eligibility. */
    direct_cc_input_reset();

    start_mtu();
    report_pnp(3, 0x1b, 1); /* Unrecognized vendor-ID source cannot unlock HID. */
    atvv_setup(false);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,2,1); /* 513-byte frame exceeds the decoder bound. */
    assert(!timer->ms);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,247);
    START();
    assert(!reserved && submitted == 2);

    start_mtu();
    report_pnp(2, 0x1b, 1);
    hids();
    atvv_setup(false);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,247);
    const unsigned prior_attempts = drive_attempts, prior_moves = movements;
    const unsigned prior_begins = begins, prior_wipes = wiped, prior_submits = submitted;
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x41,0); /* OK must not start voice or motion. */
    RX(PEER, KEY, false, 0,0);
    assert(drive_attempts == prior_attempts && begins == prior_begins);
    armed = false;
    RX(PEER, KEY, false, 0x44,0);
    assert(drive_attempts == prior_attempts + 1 && movements == prior_moves && !busy);
    armed = true;
    RX(PEER, KEY, false, 0x44,0); /* Unlocking mid-hold cannot admit the denied press. */
    assert(drive_attempts == prior_attempts + 1 && movements == prior_moves && !busy);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x45,0);
    assert(drive_attempts == prior_attempts + 2 && movements == prior_moves + 1);
    assert(drive.active == DIRECT_DRIVE_RIGHT && drive.plan.kind == DIRECT_GAIT_TURN);
    acknowledge_drive();

    START();
    audio_bytes(1600);
    assert(reserved && allocation);
    reserved = false; /* The existing turn service revoked its capture slot before release. */
    STOP();
    assert(!reserved && !allocation && !timer->ms && wiped == prior_wipes + 1 && submitted == prior_submits);
    START(); /* A fresh physical press can start after the abandoned turn. */
    audio_bytes(1600);
    STOP();
    assert(begins == prior_begins + 2 && submitted == prior_submits + 1);
    check_wav(3200);

    /* Disconnect with a held direction and an unfinished recording. The new
     * connection can reuse every numeric handle; neither state may carry over. */
    START();
    audio_bytes(1600);
    assert(reserved && allocation);
    const unsigned before_reconnect = submitted, before_disconnect_wipes = wiped;
    const unsigned before_reconnect_begins = begins, before_reconnect_moves = drive_attempts;
    direct_cc_input_reset();
    assert(!reserved && !allocation && !timer->ms && wiped == before_disconnect_wipes + 1);
    STOP();
    RX(PEER, KEY, false, 0x44,0);
    assert(submitted == before_reconnect && drive_attempts == before_reconnect_moves);

    start_mtu();
    report_pnp(2, 0x1b, 1);
    hids();
    atvv_setup(false);
    RX(PEER, KEY, false, 0x44,0); /* A held report on the same handle is not a fresh press. */
    assert(drive_attempts == before_reconnect_moves);
    START(); /* Capabilities from the first link cannot arm the second link. */
    audio_bytes(1600);
    STOP();
    assert(begins == before_reconnect_begins && submitted == before_reconnect && timer->ms == 4000);
    RX(PEER, CTL, true, 0x0b,1,0,2,3,0,247);
    audio_bytes(1600); /* Old tail and STOP with no new START cannot submit a turn. */
    STOP();
    assert(begins == before_reconnect_begins && submitted == before_reconnect && !allocation);
    RX(PEER, KEY, false, 0,0);
    fault = true; /* A fresh edge reaches admission, but a fault still blocks output. */
    RX(PEER, KEY, false, 0x44,0);
    assert(drive_attempts == before_reconnect_moves + 1 && !busy);
    fault = false;
    START();
    audio_bytes(1600);
    STOP();
    assert(begins == before_reconnect_begins + 1 && submitted == before_reconnect + 1);
    check_wav(3200);

    const unsigned before_unsafe = movements;
    RX(PEER, KEY, false, 0,0);
    calibration = (direct_calibration_t){0}; /* Like an unprovisioned board. */
    RX(PEER, KEY, false, 0x45,0);
    assert(movements == before_unsafe && !busy);
    calibration = test_calibration;
    RX(PEER, KEY, false, 0x45,0); /* Restoring calibration does not replay the press. */
    assert(movements == before_unsafe && !busy);
    RX(PEER, KEY, false, 0,0);
    mode = DIRECT_AP;
    RX(PEER, KEY, false, 0x44,0);
    assert(movements == before_unsafe && !busy);
    mode = DIRECT_AI;
    RX(PEER, KEY, false, 0,0);
    boot_down = true;
    RX(PEER, KEY, false, 0x44,0);
    assert(movements == before_unsafe && !busy);
    boot_down = false;
    RX(PEER, KEY, false, 0x44,0);
    assert(movements == before_unsafe && !busy);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0);
    assert(movements == before_unsafe + 1 && busy && drive.active == DIRECT_DRIVE_LEFT);
    acknowledge_drive();

    /* All new trusted edges take the stop path before behavior dispatch. */
    unsigned motion_before_stop = drive_attempts, capture_before_stop = begins;
    reply_active = true;
    RX(PEER, KEY, false, 0,0);
    RX(OTHER, KEY, false, 0x24,2);
    RX(PEER, KEY, true, 0x24,2);
    RX(PEER, KEY, false, 2,0x24,2);
    assert(interrupts == 0);
    RX(PEER, KEY, false, 0x41,0);  /* Non-directional Consumer usage. */
    RX(PEER, KEY, false, 0x42,0);  /* A nonzero snapshot is not another edge. */
    assert(interrupts == 1 && !direct_cc_input_feedback(now / 1000));
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x44,0);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x42,0);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x24,2);
    assert(interrupts == 4 && replays == 0 && drive_attempts == motion_before_stop);
    RX(PEER, CTL, true, 8);
    assert(interrupts == 4);
    START();
    assert(interrupts == 5 && begins == capture_before_stop && !direct_cc_input_feedback(now / 1000));
    reply_active = false;
    START(); /* No STOP on the press that interrupted, even though playback ended. */
    assert(begins == capture_before_stop && !direct_cc_input_feedback(now / 1000));
    STOP();
    RX(PEER, KEY, false, 0x24,2); /* Same held Back did not start replay. */
    assert(replays == 0);
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x24,2);
    assert(replays == 1 && !strcmp(direct_cc_input_feedback(now / 1000), "BACK"));
    RX(PEER, KEY, false, 0,0);
    RX(PEER, KEY, false, 0x42,0);
    assert(!strcmp(direct_cc_input_feedback(now / 1000), "UP"));
    assert(replays == 1 && drive_attempts == motion_before_stop + 1 &&
           begins == capture_before_stop);
    assert(busy && drive.active == DIRECT_DRIVE_FORWARD);
    acknowledge_drive();
    deny_begin = true;
    START();
    assert(begins == capture_before_stop + 1);
    STOP();

    start_mtu();
    report_pnp(1, 0x1b, 0);
    (void)take(SERVICE, 0, 0); /* Missing PnP must also skip HID. */
    start_mtu();
    report_pnp(1, 0x1b, 2);
    (void)take(SERVICE, 0, 0); /* Ambiguous PnP must skip HID. */
    direct_cc_input_reset();
    assert(pending.kind == NONE && !allocation && !handed && !timer->ms);
    puts("PASS: Chromecast HID/ATVV discovery, link/attribute gates, production motion admission and WAV ownership");
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='direct-chromecast-input-') as tmp:
        work = Path(tmp)
        (work / 'fake.h').write_text(FAKES)
        (work / 'esp_err.h').write_text('typedef int esp_err_t;\n')
        for header in ('esp_heap_caps.h', 'esp_log.h', 'esp_timer.h', 'host/ble_hs.h',
                       'nimble/nimble_port.h', 'os/os_mbuf.h'):
            stub = work / header
            stub.parent.mkdir(parents=True, exist_ok=True)
            stub.write_text('#include "fake.h"\n')
        source = (MAIN / 'direct_main.c').read_text()
        boot_gpio = next(line for line in source.splitlines() if line.startswith('#define BOOT_GPIO '))
        admission = source[source.index('static bool submit_plan('):source.index('static uint32_t pulse_duty(')]
        drive = source[source.index('typedef enum { DRIVE_OWNER_NONE,'):source.index('static void set_restart(')]
        (work / 'admission.inc').write_text(boot_gpio + '\n' + drive + admission)
        host, obj, exe = work / 'test.c', work / 'input.o', work / 'test'
        host.write_text(HARNESS)
        cc = [*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra',
              '-Werror', '-pedantic', '-g', '-fsanitize=address,undefined',
              '-fno-sanitize-recover=all', '-I', str(work), '-I', str(MAIN), '-I', str(MAIN.parent / 'components/duck_agent_port/include')]
        subprocess.run([*cc, '-Dfree=fake_free', '-Ddirect_app_remote_move=observe_remote_move',
                        '-c', str(MAIN / 'direct_chromecast_input.c'), '-o', str(obj)], check=True)
        subprocess.run([*cc, str(host), str(obj), str(MAIN / 'direct_chromecast_atvv.c'),
                        str(MAIN / 'direct_gait.c'), str(MAIN / 'direct_motion.c'), str(MAIN / 'direct_mode.c'), '-lm',
                        '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
