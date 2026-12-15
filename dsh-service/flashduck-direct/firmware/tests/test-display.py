#!/usr/bin/env python3
"""Exercise the production rasterizer without IDF/hardware. Run: python3 tests/test-display.py."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / "project" / "main"
# Independent reference glyphs: left to right, top to bottom. Assert exact case,
# every pixel, centering, scaling, background clearing and panel byte order.
GLYPHS = {
    ' ':'00000000000000', '-':'0000001f000000', '.':'00000000000606',
    '/':'01010204081010', ':':'00060600060600', '+':'0004041f040400',
    '0':'0e11131519110e','1':'040c040404040e','2':'0e11010204081f',
    '3':'1e01010e01011e','4':'02060a121f0202','5':'1f10101e01011e',
    '6':'0608101e11110e','7':'1f010204080808','8':'0e11110e11110e','9':'0e11110f01020c',
    'A':'0e11111f111111','B':'1e11111e11111e','C':'0e11101010110e','D':'1c12111111121c',
    'E':'1f10101e10101f','F':'1f10101e101010','H':'1111111f111111','I':'0e04040404040e',
    'L':'1010101010101f','M':'111b1515111111','O':'0e11111111110e','P':'1e11111e101010',
    'R':'1e11111e141211','S':'0f10100e01011e','T':'1f040404040404','W':'11111115151b11',
    'a':'00000e010f110f','c':'00000e1110110e','h':'10101619111111','k':'10101214181412',
    'e':'00000e111f100e','g':'00000f110f010e','i':'04000c0404040e',
    'n':'00001e11111111','r':'00001619101010','y':'000011110f010e',
    'l':'0c04040404040e','p':'00001e111e1010','s':'00000f100e011e','t':'08081e08080906','u':'0000111111130d',
}
GLYPHS.update(V='11111111110a04',Y='11110a04040404',G='0e11101711110e',N='11191915131311',
              K='11121418141211',U='1111111111110e',J='0702020202120c',Q='0e11111115120d',
              X='11110a040a1111',Z='1f01020408101f')
W = 240
WHITE, AQUA = bytes.fromhex('ffff'), bytes.fromhex('6f5e')


def raster(lines):
    image = bytearray(2 * W * W)
    for text, top, scale, color in lines:
        x0 = (W - (6*len(text)-1)*scale) // 2
        for n, ch in enumerate(text):
            for row, bits in enumerate(bytes.fromhex(GLYPHS[ch])):
                for col in range(5):
                    if bits & (1 << (4-col)):
                        for dy in range(scale):
                            for dx in range(scale):
                                x = x0 + (6*n+col)*scale + dx
                                y = top + row*scale + dy
                                assert 0 <= x < W and 0 <= y < W and (x-120)**2 + (y-120)**2 <= 116**2
                                offset = 2*(W*y+x)
                                image[offset:offset+2] = color
    return image


def ap(ssid, title="CONFIG MODE"):

    return raster([(title,34,2,AQUA),('SSID',64,2,AQUA),(ssid,83,2,WHITE),
                   ('PASSWORD',111,2,AQUA),('66668888',130,3,WHITE),
                   ('http://',163,2,AQUA),('192.168.4.1/',183,2,WHITE)])


HARNESS = '''
#include <assert.h>
#include <stdio.h>
#define DIRECT_DISPLAY_RENDER_TEST 1
#include "direct_display.c"
/* Only this virtual panel transport is a substitute. All production page strings,
 * layout/cropping decisions, glyphs and pixel rendering run without modification. */
static esp_err_t device_present(const line_t *lines, size_t count) {
    static uint8_t frame[SIDE*SIDE*2];
    static uint8_t scratch[SIDE*BAND*2];
    assert(layout_ok(lines,count));
    for (unsigned y=0; y<SIDE; y+=BAND) {
        memset(scratch, 0xa5, sizeof(scratch));
        render_band(scratch,y,lines,count);
        memcpy(frame+y*SIDE*2,scratch,sizeof(scratch));
    }
    assert(fwrite(frame,1,sizeof(frame),stdout)==sizeof(frame));
    return ESP_OK;
}
int main(void) {
    assert(direct_display_ap(NULL,"66668888")==ESP_ERR_INVALID_ARG);
    assert(direct_display_ap("FlashDuck-ABCDEF",NULL)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ap("FlashDuck-ABCDEF","")==ESP_ERR_INVALID_ARG);
    assert(direct_display_ap("FlashDuck-ABCDEF","bad!")==ESP_ERR_INVALID_ARG);
    assert(direct_display_ap("FlashDuck-0123456789ABCDEF", "66668888")==ESP_ERR_INVALID_ARG);
    assert(direct_display_ap("FlashDuck-ABCDEF",DIRECT_HOTSPOT_PASSWORD)==ESP_OK);
    const char *states[] = {"START", "NEED CONFIG", "CONNECTING", "USB CHAT", "Please retry", "AI INIT ERROR"};
    for (unsigned i=0; i<COUNT(states); ++i) assert(direct_display_ai(states[i])==ESP_OK);
    assert(direct_display_ap_voice("FlashDuck-ABCDEF",DIRECT_HOTSPOT_PASSWORD)==ESP_OK);
    assert(direct_display_ap("FlashDuck-095742",DIRECT_HOTSPOT_PASSWORD)==ESP_OK);
    assert(direct_display_pairing(NULL,180)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("123",180)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("12345",180)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("023O",180)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("0123",0)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("0123",181)==ESP_ERR_INVALID_ARG);
    assert(direct_display_pairing("0123",180)==ESP_OK);
    assert(direct_display_pairing("0123",1)==ESP_OK);
    assert(direct_display_ble_pairing(NULL,60)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ble_pairing("12345",60)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ble_pairing("12345x",60)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ble_pairing("012345",0)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ble_pairing("012345",301)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ble_pairing("012345",300)==ESP_OK);
    assert(direct_display_ble_pairing("012345",1)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_IDLE)==ESP_ERR_INVALID_ARG);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCHING)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_CONNECTING)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_PAIRING)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_NOT_FOUND)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_ERROR)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_CONNECT_ERROR)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_PAIR_ERROR)==ESP_OK);
    assert(direct_display_chromecast(DIRECT_BLE_SEARCH_BUSY)==ESP_OK);
    assert(direct_display_ai("PAIRED")==ESP_OK);
#define ON DIRECT_BLE_REMOTE_CONNECTED
#define OFF DIRECT_BLE_REMOTE_OFFLINE
    assert(direct_display_ai_feedback("SAY WAKE","WAKE OK",OFF)==ESP_OK);
    assert(direct_display_ai_feedback("SAY COMMAND","WAKE OK",OFF)==ESP_OK);
    assert(direct_display_ai_feedback("WAIT 8S","WAKE OK",OFF)==ESP_OK);
    assert(direct_display_ai_feedback("SAY WAKE","CUE ERROR",OFF)==ESP_OK);
    assert(direct_display_ai_feedback("SAY COMMAND",NULL,OFF)==ESP_OK);
    assert(direct_display_ai_feedback("SAY WAKE","BAD!",ON)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ai_feedback("SAY WAKE",NULL,99)==ESP_ERR_INVALID_ARG);
    assert(direct_display_ai_feedback("SAY WAKE",NULL,DIRECT_BLE_REMOTE_CONNECTING)==ESP_OK);
    const char *keys[] = {"UP", "DOWN", "LEFT", "RIGHT", "VOICE", "BACK"};
    for (unsigned i=0; i<COUNT(keys); ++i) assert(direct_display_ai_feedback("SAY WAKE",keys[i],ON)==ESP_OK);
    assert(direct_display_ai_feedback("Listening","VOICE",ON)==ESP_OK);
    assert(direct_display_ai_feedback("Thinking",NULL,ON)==ESP_OK);
    assert(direct_display_ai_feedback("Speaking","UP",ON)==ESP_OK);
    assert(direct_display_ai_feedback("Speaking",NULL,ON)==ESP_OK);
    assert(direct_display_ai_feedback("SAY WAKE",NULL,ON)==ESP_OK);
    assert(direct_display_ai_feedback("SAY WAKE",NULL,OFF)==ESP_OK);
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='flashduck-lcd-test-') as d:
        tmp = Path(d)
        (tmp/'esp_err.h').write_text('typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 258\n')
        (tmp/'host.c').write_text(HARNESS)
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-I', str(tmp), '-I', str(MAIN), str(tmp/'host.c'), '-o', str(tmp/'host')], check=True)
        frames = subprocess.check_output([str(tmp/'host')])
    def ai(status, feedback=None, remote=None):
        lines = [('DUCKCLAW',38 if remote else 66,2,AQUA),('AI MODE',96,3,WHITE),(status,145,2,AQUA)]
        if remote:
            lines.append(('REMOTE ' + remote, 64, 2, bytes.fromhex({
                'OFFLINE': 'a534', 'CONNECTING': 'fd20', 'CONNECTED': '7fe0',
            }[remote])))
        return raster(lines + [(feedback,176,2,WHITE)] if feedback else lines)
    expected = ap('FlashDuck-ABCDEF') + b''.join(ai(s) for s in (
        'START', 'NEED CONFIG', 'CONNECTING', 'USB CHAT', 'Please retry', 'AI INIT ERROR'))
    expected += ap('FlashDuck-ABCDEF', 'VOICE: CONFIG') + ap('FlashDuck-095742')
    for timer in ('3:00', '0:01'):
        expected += raster([('PAIR DUCK',46,2,AQUA),('0123',83,5,WHITE),(timer,135,3,WHITE),('MY DEVICES',178,2,AQUA)])
    for timer in ('5:00', '0:01'):
        expected += raster([('BLE PAIR',46,2,AQUA),('012345',83,5,WHITE),(timer,135,3,WHITE),('LOCAL REMOTE',178,2,AQUA)])
    for status in ('SEARCHING', 'CONNECTING', 'PAIRING', 'NOT FOUND', 'SEARCH ERROR',
                   'CONNECT ERROR', 'PAIR ERROR', 'REMOTE BUSY'):
        lines = [('CHROMECAST',58,2,AQUA), (status,94,2,WHITE)]
        if status == 'SEARCHING':
            lines += [('HOLD',134,2,AQUA), ('HOME + BACK',162,2,WHITE)]
        elif status in ('CONNECTING', 'PAIRING'):
            lines += [('PLEASE WAIT',134,2,AQUA)]
        else:
            lines += [('TRY AGAIN',134,2,AQUA)]
        expected += raster(lines)
    expected += ai('PAIRED')
    expected += b''.join(ai(s, 'WAKE OK', 'OFFLINE') for s in ('SAY WAKE','SAY COMMAND','WAIT 8S'))
    expected += ai('SAY WAKE', 'CUE ERROR', 'OFFLINE') + ai('SAY COMMAND', remote='OFFLINE')
    expected += ai('SAY WAKE', remote='CONNECTING')
    expected += b''.join(ai('SAY WAKE', k, 'CONNECTED') for k in ('UP', 'DOWN', 'LEFT', 'RIGHT', 'VOICE', 'BACK'))
    expected += b''.join(ai(s, k, 'CONNECTED') for s, k in (
        ('Listening', 'VOICE'), ('Thinking', None), ('Speaking', 'UP'), ('Speaking', None), ('SAY WAKE', None)))
    expected += ai('SAY WAKE', remote='OFFLINE')
    if frames != expected:
        raise AssertionError('actual 240x240 RGB565 pages differ from the expected AP/AI/pairing text')
    print(f'PASS LCD: {len(frames) // (2 * W * W)} complete 240x240 RGB565 frames, including AI errors, pairing, key feedback, voice states and wake/cue status')


if __name__ == '__main__':
    main()
