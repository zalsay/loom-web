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
    '/':'01010204081010', ':':'00060600060600',
    '0':'0e11131519110e','1':'040c040404040e','2':'0e11010204081f',
    '3':'1e01010e01011e','4':'02060a121f0202','5':'1f10101e01011e',
    '6':'0608101e11110e','7':'1f010204080808','8':'0e11110e11110e','9':'0e11110f01020c',
    'A':'0e11111f111111','B':'1e11111e11111e','C':'0e11101010110e','D':'1c12111111121c',
    'E':'1f10101e10101f','F':'1f10101e101010','H':'1111111f111111','I':'0e04040404040e',
    'L':'1010101010101f','M':'111b1515111111','O':'0e11111111110e','P':'1e11111e101010',
    'R':'1e11111e141211','S':'0f10100e01011e','T':'1f040404040404','W':'11111115151b11',
    'a':'00000e010f110f','c':'00000e1110110e','h':'10101619111111','k':'10101214181412',
    'l':'0c04040404040e','p':'00001e111e1010','s':'00000f100e011e','t':'08081e08080906','u':'0000111111130d',
}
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


def ap(ssid):
    return raster([('WI-FI HOTSPOT',34,2,AQUA),('SSID',64,2,AQUA),(ssid,83,2,WHITE),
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
    assert(direct_display_ble()==ESP_OK);
    assert(direct_display_ap("FlashDuck-095742",DIRECT_HOTSPOT_PASSWORD)==ESP_OK);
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
    expected = ap('FlashDuck-ABCDEF') + raster([('FlashDuck',87,2,AQUA),('BLE MODE',120,3,WHITE)]) + ap('FlashDuck-095742')
    if frames != expected:
        raise AssertionError('actual 240x240 RGB565 pages differ from the expected visible AP/BLE/AP text')
    print('PASS LCD: three complete 240x240 RGB565 frames; case-exact SSID, password, URL, BLE clears AP credentials; no hardware contacted')


if __name__ == '__main__':
    main()
