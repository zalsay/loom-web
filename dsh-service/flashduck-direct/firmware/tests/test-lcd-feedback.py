#!/usr/bin/env python3
"""Run the production LCD page selector against simulated status changes."""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path

MAIN = Path(__file__).resolve().parents[1] / 'project/main'
PRELUDE = r'''
#include <assert.h>
#include <string.h>
#include "direct_agent.h"
#include "direct_chromecast_input.h"
#include "direct_display.h"
#include "direct_pairing.h"
#include "direct_voice_test.h"
#define ESP_LOGW(tag, fmt, detail) assert(!"LCD draw failed")
static bool ble_pin, speaking, thinking, capturing, pending, followup;
static unsigned frames, wake_event;
static const char *key, *last_key;
static char last_text[32];
static direct_agent_state_t agent = DUCK_AGENT_READY;
static direct_pairing_view_t cloud;
static direct_ble_search_state_t search;

direct_agent_state_t direct_agent_state(void) { return agent; }
bool direct_voice_followup_pending(void) { return followup; }
unsigned direct_voice_wake_feedback(void) { return wake_event; }
const char *direct_cc_input_feedback(uint64_t now) { (void)now; return key; }
bool direct_voice_waiting_for_reply(void) { return thinking; }
bool direct_tts_playing_pcm(void) { return speaking; }
bool direct_turn_wav_pending(void) { return pending; }
bool direct_turn_remote_capture_active(void) { return capturing; }
direct_pairing_view_t direct_pairing_view(char code[DIRECT_PAIRING_CODE_LEN + 1], unsigned *s)
{ strcpy(code, "1234"); *s = 150; return cloud; }
bool direct_ble_pairing_view(char code[7], unsigned *s)
{ strcpy(code, "654321"); *s = 15; return ble_pin; }
static direct_ble_remote_link_t remote, last_remote;

direct_ble_search_state_t direct_ble_chromecast_search_view(direct_ble_remote_link_t *link)
{ *link = remote; return search; }
esp_err_t direct_display_ai_feedback(const char *text, const char *feedback, direct_ble_remote_link_t link)
{ ++frames; strcpy(last_text, text); last_key = feedback; last_remote = link; return ESP_OK; }
esp_err_t direct_display_pairing(const char *code, unsigned s)
{ assert(!strcmp(code, "1234") && s == 150); return direct_display_ai_feedback("CLOUD PIN", NULL, 0); }
esp_err_t direct_display_ble_pairing(const char *code, unsigned s)
{ assert(!strcmp(code, "654321") && s == 15); return direct_display_ai_feedback("BLE PIN", NULL, 0); }
esp_err_t direct_display_chromecast(direct_ble_search_state_t s)
{ assert(s == DIRECT_BLE_SEARCHING); return direct_display_ai_feedback("SEARCH", NULL, 0); }
'''
TEST = r'''
static void expect(unsigned n, const char *text, const char *feedback)
{
    assert(frames == n && !strcmp(last_text, text));
    if (feedback) assert(last_key && !strcmp(last_key, feedback));
    else assert(!last_key);
}

int main(void)
{
    lcd_view_t view = {0};
    direct_voice_test_t test = {0};
    direct_wake_feedback_t wake = {0};
    uint64_t now = 0;
#define TICK() update_ai_screen(&view, &test, &wake, ++now)
    TICK(); expect(1, "SAY WAKE", NULL);
    TICK(); expect(1, "SAY WAKE", NULL);
    key = "UP"; TICK(); expect(2, "SAY WAKE", "UP");
    speaking = true; TICK(); expect(3, "Speaking", "UP");
    key = NULL; TICK(); expect(4, "Speaking", NULL);
    speaking = false; TICK(); expect(5, "SAY WAKE", NULL);
    capturing = true; key = "VOICE"; TICK(); expect(6, "Listening", "VOICE");
    capturing = false; pending = true; TICK(); expect(7, "Thinking", "VOICE");
    TICK(); expect(7, "Thinking", "VOICE");
    thinking = true; TICK(); expect(7, "Thinking", "VOICE");
    key = NULL; speaking = true; TICK(); expect(8, "Speaking", NULL);
    pending = false; thinking = false; TICK(); expect(8, "Speaking", NULL);
    speaking = false; TICK(); expect(9, "SAY WAKE", NULL);
    thinking = true; TICK(); expect(10, "Thinking", NULL);
    thinking = false; agent = DUCK_AGENT_TURN_ERROR; TICK(); expect(11, "Please retry", NULL);
    cloud = DUCK_PAIR_CODE; key = "DOWN"; TICK(); expect(12, "CLOUD PIN", NULL);
    speaking = true; key = "RIGHT"; TICK(); expect(12, "CLOUD PIN", NULL);
    search = DIRECT_BLE_SEARCHING; TICK(); expect(13, "SEARCH", NULL);
    ble_pin = true; TICK(); expect(14, "BLE PIN", NULL);
    ble_pin = false; search = DIRECT_BLE_SEARCH_IDLE;
    cloud = DUCK_PAIR_HIDDEN; speaking = false; key = NULL;
    followup = true; wake_event = 2; TICK(); expect(15, "SAY COMMAND", "WAKE OK");
    key = "LEFT"; TICK(); expect(16, "SAY COMMAND", "LEFT");
    key = NULL; TICK(); expect(17, "SAY COMMAND", "WAKE OK");
    followup = false; agent = DUCK_AGENT_READY; now += DIRECT_WAKE_FEEDBACK_MS;
    TICK(); expect(18, "SAY WAKE", NULL);
    assert(last_remote == DIRECT_BLE_REMOTE_OFFLINE);
    remote = DIRECT_BLE_REMOTE_CONNECTING; TICK(); expect(19, "SAY WAKE", NULL);
    assert(last_remote == DIRECT_BLE_REMOTE_CONNECTING);
    remote = DIRECT_BLE_REMOTE_CONNECTED; key = "DOWN";
    TICK(); expect(20, "SAY WAKE", "DOWN");
    assert(last_remote == DIRECT_BLE_REMOTE_CONNECTED);
    key = NULL; capturing = true; TICK(); expect(21, "Listening", NULL);
    assert(last_remote == DIRECT_BLE_REMOTE_CONNECTED);
    capturing = false; thinking = true; TICK(); expect(22, "Thinking", NULL);
    remote = DIRECT_BLE_REMOTE_OFFLINE; TICK(); expect(23, "Thinking", NULL);
    assert(last_remote == DIRECT_BLE_REMOTE_OFFLINE);
    TICK(); expect(23, "Thinking", NULL);
    puts("PASS LCD state selection: persistent remote status, key/voice overlays, priority and no redundant redraws");
}
'''


def main():
    source = (MAIN / 'direct_main.c').read_text()
    start = source.index('typedef enum { LCD_NONE,')
    end = source.index('static void handle_button_release(', start)
    with tempfile.TemporaryDirectory(prefix='duck-lcd-state-') as d:
        tmp = Path(d)
        (tmp / 'esp_err.h').write_text('typedef int esp_err_t;\n#define ESP_OK 0\n')
        (tmp / 'duck_board_key.h').write_text('#define DUCK_BOARD_KEY_BYTES 32u\n')
        (tmp / 'test.c').write_text(PRELUDE + source[start:end] + TEST)
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-I', str(tmp), '-I', str(MAIN), str(tmp / 'test.c'), '-o', str(tmp / 'check')], check=True)
        subprocess.run([str(tmp / 'check')], check=True, timeout=5)


if __name__ == '__main__':
    main()
