#!/usr/bin/env python3
"""Run production boot/switch, BOOT arming and motion admission on the host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project/main'

PRELUDE = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "direct_app.h"
#include "direct_motion.h"

typedef enum {
    ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC,
    ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP,
    ESP_RST_BROWNOUT, ESP_RST_SDIO, ESP_RST_USB, ESP_RST_JTAG, ESP_RST_EFUSE,
    ESP_RST_PWR_GLITCH, ESP_RST_CPU_LOCKUP,
} esp_reset_reason_t;
typedef int esp_err_t;
enum {ESP_OK, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_TYPE_MISMATCH, ESP_FAIL};
static const int settings=1;
static const char *TAG="mode";
static direct_mode_t mode;
static bool armed,voice_test_boot,locked,present;
static uint8_t value,pending;
static uint64_t restart_at;
static esp_err_t get_error,set_error,commit_error;
static unsigned sets,commits;
static bool busy,fault,boot_down;
static const int motion_task=3;
static direct_calibration_t calibration;
static direct_leg_calibration_t leg_calibration;
static uint16_t target_pulse;
static uint8_t motion_plan[DIRECT_REMOTE_PLAN_MAX],motion_plan_count,motion_plan_index;
static unsigned notifies,enrollments;
enum {GPIO_NUM_0};
static int gpio_get_level(int gpio){assert(gpio==GPIO_NUM_0 && locked);return !boot_down;}
static void xTaskNotifyGive(int task){assert(task==motion_task && !locked && busy);notifies++;}
static bool direct_ble_open_pairing(void){assert(!locked);enrollments++;return true;}
static uint64_t now_ms(void){return 101;}
static void state_lock(void){assert(!locked);locked=true;}
static void state_unlock(void){assert(locked);locked=false;}
static const char *esp_err_to_name(esp_err_t e){(void)e;return "mock error";}
static void log_message(const char *tag,const char *fmt,...){(void)tag;(void)fmt;}
#define ESP_LOGE log_message
#define ESP_LOGW log_message
#define ESP_LOGI log_message
static esp_err_t nvs_get_u8(int handle,const char *key,uint8_t *dest){
    assert(handle==settings && !strcmp(key,"boot_mode"));
    if(get_error!=ESP_OK)return get_error;
    if(!present)return ESP_ERR_NVS_NOT_FOUND;
    *dest=value;return ESP_OK;
}
static esp_err_t nvs_set_u8(int handle,const char *key,uint8_t n){
    assert(handle==settings && !strcmp(key,"boot_mode"));sets++;
    pending=n;return set_error;
}
static esp_err_t nvs_commit(int handle){
    assert(handle==settings);commits++;
    if(commit_error==ESP_OK){value=pending;present=true;}
    return commit_error;
}
'''

TEST = r'''
static void boot(esp_reset_reason_t reason,direct_mode_t want,bool test){
    mode=load_boot_mode(reason);
    assert(mode==want && voice_test_boot==test && !locked);
}
static void check_motion(void){
    /* Arming is a separate physical action and does not generate a PWM request. */
    mode=DIRECT_AI;armed=false;
    handle_button_release(DEBOUNCE_MS);
    assert(!armed && !notifies);
    armed=true; /* Even an armed state cannot authorize an uncalibrated request. */
    assert(!direct_app_remote_move(1) && !busy && !notifies);
    armed=false;
    calibration=(direct_calibration_t){.center_us=1500,.left_us=1600,.right_us=1400};
    handle_button_release(DEBOUNCE_MS-1);
    assert(!armed && !direct_app_remote_move(1));
    handle_button_release(BLE_PAIR_HOLD_MS);
    assert(!armed && enrollments==1 && !notifies);
    handle_button_release(BLE_PAIR_HOLD_MS-1);
    assert(armed && enrollments==1 && !notifies);
    boot_down=true;
    assert(!direct_app_remote_move(1) && !notifies);
    boot_down=false;
    assert(!direct_app_move(1) && !direct_app_remote_move(3) && !notifies);
    /* Gait admission stays off until all four leg joints and the neck are
       independently calibrated. */
    assert(direct_app_remote_drive(DIRECT_DRIVE_FORWARD) == DIRECT_DRIVE_DISABLED);
    drive.enabled = true;
    direct_remote_control_t forward = {0};
    forward.kind = DIRECT_REMOTE_CONTROL_GAIT;
    forward.gait.kind = DIRECT_GAIT_WALK;
    forward.gait.direction = 1;
    forward.gait.steps = 1;
    assert(!direct_app_remote_action(&forward) && !busy && !notifies);
    leg_calibration = (direct_leg_calibration_t){{
        {1500, 500, 2500}, {1500, 500, 2500}, {1500, 500, 2500}, {1500, 500, 2500},
    }};
    assert(direct_app_remote_drive(DIRECT_DRIVE_FORWARD) == DIRECT_DRIVE_ACCEPTED);
    assert(busy && drive.active == DIRECT_DRIVE_FORWARD && notifies == 1 &&
           drive.owner == DRIVE_OWNER_CHROMECAST && drive.plan.kind == DIRECT_GAIT_WALK &&
           drive.plan.steps == 1);
    assert(!direct_app_remote_action(&forward) && notifies == 1);
    direct_app_remote_chromecast_stop();
    assert(drive.stop_requested);
    drive.active = DIRECT_DRIVE_STOP;
    drive.owner = DRIVE_OWNER_NONE;
    drive.stop_requested = false;
    drive.restart_after_ms = 0;
    busy = false;
    const unsigned gait_notifies = notifies;
    assert(direct_app_remote_move(1));
    assert(busy && notifies==gait_notifies+1 && motion_plan_count==1 && motion_plan_index==0 &&
           motion_plan[0]==1 && target_pulse==1600);
    assert(!direct_app_remote_move(2) && notifies==gait_notifies+1 && target_pulse==1600);
    busy=false; /* Simulated worker completion; a rejected press was not queued. */
    fault=true;
    assert(!direct_app_remote_move(2) && notifies==gait_notifies+1 && !busy);
    fault=false;
    assert(direct_app_remote_move(2));
    assert(busy && notifies==gait_notifies+2 && motion_plan_count==1 && motion_plan[0]==2 && target_pulse==1400);
    busy=false;
    mode=DIRECT_AP;
    assert(!direct_app_remote_move(1) && notifies==gait_notifies+2 && !busy);
    assert(direct_app_move(1) && target_pulse==1600 && notifies==gait_notifies+3);
    busy=false;
    mode=DIRECT_AI;
    handle_button_release(RECOVERY_HOLD_MS);
    assert(mode==DIRECT_RESTARTING && !armed && enrollments==1);
    assert(!direct_app_remote_move(1) && !busy && notifies==gait_notifies+3 && !locked);
    puts("PASS: production motion admission rejects uncalibrated, unarmed, BOOT held, wrong-mode, busy and faulted requests");
}
int main(void){
    drive_watchdog_locked(101,false); /* Keep the production fail-safe in this harness. */
    boot(ESP_RST_POWERON,DIRECT_AP,false);
    assert(!sets && !commits && !direct_app_request_mode(DIRECT_AP));
    armed=true;
    assert(direct_app_start_ai(false) && mode==DIRECT_RESTARTING && !armed && restart_at==1101);
    assert(present && value==DIRECT_AI && sets==1 && commits==1);
    assert(!direct_app_start_ai(true));
    boot(ESP_RST_SW,DIRECT_AI,false);
    boot(ESP_RST_POWERON,DIRECT_AI,false);
    boot(ESP_RST_USB,DIRECT_AI,false);
    assert(sets==1 && commits==1); /* No writes on ordinary AI boots. */
    assert(direct_app_request_mode(DIRECT_AP) && mode==DIRECT_RESTARTING && restart_at==251);
    assert(value==DIRECT_AP);
    boot(ESP_RST_SW,DIRECT_AP,false);
    boot(ESP_RST_POWERON,DIRECT_AP,false);
    assert(direct_app_start_ai(true) && value==DIRECT_BOOT_AI_VOICE_TEST);
    boot(ESP_RST_SW,DIRECT_AI,true);
    assert(value==DIRECT_AI);
    boot(ESP_RST_POWERON,DIRECT_AI,false);
    assert(direct_app_request_mode(DIRECT_AP));
    boot(ESP_RST_SW,DIRECT_AP,false);

    const esp_reset_reason_t failures[]={ESP_RST_PANIC,ESP_RST_INT_WDT,ESP_RST_TASK_WDT,ESP_RST_WDT,
        ESP_RST_BROWNOUT,ESP_RST_PWR_GLITCH,ESP_RST_CPU_LOCKUP,ESP_RST_UNKNOWN};
    for(unsigned i=0;i<sizeof(failures)/sizeof(*failures);i++){
        assert(direct_app_start_ai(i==0)); /* Crash must discard an outstanding LCD test. */
        boot(failures[i],DIRECT_AP,false);
        assert(value==DIRECT_AP);
        unsigned before=sets;
        boot(ESP_RST_POWERON,DIRECT_AP,false);
        assert(sets==before);
    }
    value=DIRECT_PAD_RESERVED;
    unsigned before=sets;
    boot(ESP_RST_POWERON,DIRECT_AP,false);
    assert(sets==before);
    value=DIRECT_AI;get_error=ESP_ERR_NVS_TYPE_MISMATCH;
    boot(ESP_RST_POWERON,DIRECT_AP,false);
    assert(sets==before);
    get_error=ESP_OK;
    set_error=ESP_FAIL;unsigned before_commit=commits;
    assert(!direct_app_start_ai(false) && mode==DIRECT_AP && commits==before_commit);
    set_error=ESP_OK;commit_error=ESP_FAIL;
    assert(!direct_app_start_ai(false) && mode==DIRECT_AP);
    boot(ESP_RST_PANIC,DIRECT_AP,false); /* Never start AI if recovery write fails. */
    value=DIRECT_BOOT_AI_VOICE_TEST;
    boot(ESP_RST_POWERON,DIRECT_AI,false); /* Suppress test when it cannot be consumed. */
    puts("PASS: production mode selector and switch paths: power cycle, explicit return, one-shot test, latched crash recovery and NVS errors");
    commit_error=ESP_OK;
    check_motion();
}
'''


def main():
    source = (MAIN / 'direct_main.c').read_text()
    start = source.index('typedef enum { DRIVE_OWNER_NONE,')
    end = source.index('static uint32_t pulse_duty(')
    button_start = source.index('static void handle_button_release(')
    button_end = source.index('static void button_and_watchdog(')
    defines = '\n'.join(line for line in source.splitlines()
                        if line.startswith(('#define BOOT_MODE_KEY ', '#define RECOVERY_RESTART_DELAY_MS ',
                                            '#define WEB_RESTART_DELAY_MS ', '#define BOOT_GPIO ',
                                            '#define DEBOUNCE_MS ', '#define BLE_PAIR_HOLD_MS ',
                                            '#define RECOVERY_HOLD_MS ')))
    with tempfile.TemporaryDirectory(prefix='duck-mode-test-') as directory:
        d = Path(directory)
        harness = d / 'harness.c'
        harness.write_text(PRELUDE + defines + '\n' + source[start:end] + source[button_start:button_end] + TEST)
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-I', str(MAIN), str(harness), str(MAIN / 'direct_mode.c'),
                        str(MAIN / 'direct_motion.c'), str(MAIN / 'direct_gait.c'), '-lm', '-o', str(d / 'check')], check=True)
        subprocess.run([str(d / 'check')], check=True, timeout=5)


if __name__ == '__main__':
    main()
