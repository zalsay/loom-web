#!/usr/bin/env python3
"""Run CAM Wi-Fi parsing and persistence against pinned cJSON and a fake NVS."""
import argparse
import os
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

PROJECT = Path(__file__).resolve().parents[1] / 'project'
PORT = PROJECT / 'components' / 'duck_agent_port'
NVS = '''#pragma once
#include "esp_err.h"
#include <stddef.h>
typedef int nvs_handle_t;
typedef enum {NVS_READONLY,NVS_READWRITE} nvs_open_mode_t;
enum {ESP_ERR_NOT_FOUND=500,ESP_ERR_NVS_NOT_FOUND,ESP_ERR_NVS_INVALID_LENGTH,ESP_ERR_NVS_TYPE_MISMATCH};
esp_err_t nvs_open_from_partition(const char *, const char *, nvs_open_mode_t, nvs_handle_t *);
esp_err_t nvs_get_str(nvs_handle_t, const char *, char *, size_t *);
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
'''
HARNESS = r'''
#include "direct_wifi.h"
#include "nvs.h"
enum { STORE_BYTES=779, VERSION_OFFSET=0, SELECTED_OFFSET=1, USED_OFFSET=2, SLOTS_OFFSET=3 };
static unsigned char pending[STORE_BYTES], stored[STORE_BYTES];
static direct_wifi_config_t v1;
static const char *legacy_ssid, *legacy_psk;
static size_t v1_size, v2_size;
static bool present, have_v1, have_v2, have_pending, opened;
static esp_err_t init_error, open_error, v1_error, v1_data_error, v2_error, v2_data_error, legacy_error, set_error, commit_error;
static unsigned writes, commits, legacy_reads, v1_reads;

static void reset(void) {
    assert(!opened);
    present=have_v1=have_v2=have_pending=false;
    legacy_ssid=legacy_psk=NULL;
    init_error=open_error=v1_error=v1_data_error=v2_error=v2_data_error=legacy_error=set_error=commit_error=ESP_OK;
    writes=commits=legacy_reads=v1_reads=0;
    v1_size=sizeof(v1); v2_size=sizeof(stored);
    memset(&v1,0,sizeof(v1)); memset(stored,0,sizeof(stored)); memset(pending,0,sizeof(pending));
}
esp_err_t nvs_flash_init_partition(const char *part) {
    assert(!strcmp(part,"duck_agent")); return init_error;
}
esp_err_t nvs_open_from_partition(const char *part,const char *ns,nvs_open_mode_t mode,nvs_handle_t *h) {
    assert(!opened && !strcmp(part,"duck_agent") && !strcmp(ns,"agent_cfg"));
    if(open_error!=ESP_OK) return open_error;
    if(!present && mode==NVS_READONLY) return ESP_ERR_NVS_NOT_FOUND;
    present=opened=true; *h=mode; return ESP_OK;
}
static esp_err_t get(const void *value,size_t len,void *out,size_t *n) {
    if(!value) return ESP_ERR_NVS_NOT_FOUND;
    esp_err_t err=out && *n<len ? ESP_ERR_NVS_INVALID_LENGTH : ESP_OK;
    *n=len;
    if(err==ESP_OK && out) memcpy(out,value,len);
    return err;
}
esp_err_t nvs_get_str(nvs_handle_t h,const char *key,char *out,size_t *n) {
    assert(opened && (h==NVS_READONLY || h==NVS_READWRITE));
    assert(!strcmp(key,"ssid") || !strcmp(key,"psk"));
    ++legacy_reads;
    if(legacy_error!=ESP_OK) return legacy_error;
    const char *value=!strcmp(key,"ssid") ? legacy_ssid : legacy_psk;
    return get(value,value ? strlen(value)+1 : 0,out,n);
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n) {
    assert(opened && (h==NVS_READONLY || h==NVS_READWRITE));
    if(!strcmp(key,"web_wifi_v1")) {
        ++v1_reads;
        if(v1_error!=ESP_OK) return v1_error;
        if(out && v1_data_error!=ESP_OK) return v1_data_error;
        return get(have_v1 ? &v1 : NULL,v1_size,out,n);
    }
    assert(!strcmp(key,"web_wifi_v2"));
    if(v2_error!=ESP_OK) return v2_error;
    if(out && v2_data_error!=ESP_OK) return v2_data_error;
    return get(have_v2 ? stored : NULL,v2_size,out,n);
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *in,size_t n) {
    assert(opened && h==NVS_READWRITE && !strcmp(key,"web_wifi_v2") && n==sizeof(stored));
    ++writes;
    if(set_error!=ESP_OK) return set_error;
    memcpy(pending,in,n); have_pending=true; return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
    assert(opened && h==NVS_READWRITE && have_pending);
    ++commits;
    if(commit_error!=ESP_OK) return commit_error;
    memcpy(stored,pending,sizeof(stored)); have_v2=true; v2_size=sizeof(stored); return ESP_OK;
}
void nvs_close(nvs_handle_t h) {
    assert(opened && (h==NVS_READONLY || h==NVS_READWRITE));
    opened=have_pending=false;
}
#define WIFI(ssid,password) "{\"ssid\":" ssid ",\"password\":" password "}"
static void test_parse(void) {
    direct_wifi_config_t c;
    const char good[] = WIFI("\"客厅 WiFi\"", "\"door42\\\"\\\\\"");
    assert(direct_wifi_parse(good,sizeof(good)-1,&c)==ESP_OK);
    assert(!strcmp(c.ssid,"客厅 WiFi") && !strcmp(c.password,"door42\"\\"));
    const char *bad[] = {
        "", "{}", "[]", WIFI("\"\"", "\"sample123\""),
        WIFI("\"lab\"", "\"\""), WIFI("\"lab\"", "\"short\""),
        WIFI("\"123456789012345678901234567890123\"", "\"sample123\""),
        WIFI("\"lab\"", "\"sample\\t123\""), WIFI("\"lab\"", "\"示例密码1234\""),
        WIFI("\"lab\"", "\"sample123\\u0000hidden\""), WIFI("\"lab\"", "null"),
        WIFI("\"lab\"", "\"sample123\"") " garbage",
        "{\"ssid\":\"a\",\"ssid\":\"b\",\"password\":\"sample123\"}",
        "{\"ssid\":\"lab\",\"psk\":\"sample123\"}",
        "{\"ssid\":\"lab\",\"password\":\"sample123\",\"edu_token\":\"no\"}",
    };
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        assert(direct_wifi_parse(bad[i],strlen(bad[i]),&c)==ESP_ERR_INVALID_ARG);
        assert(!c.ssid[0] && !c.password[0]);
    }
    const char embedded_nul[] = WIFI("\"lab\"", "\"sample123\"") "\0trailing";
    assert(direct_wifi_parse(embedded_nul,sizeof(embedded_nul)-1,&c)==ESP_ERR_INVALID_ARG);
}

static void expect_load(esp_err_t error,const char *ssid,const char *password) {
    direct_wifi_config_t c;
    memset(&c,0x5a,sizeof(c));
    assert(direct_wifi_load(&c)==error);
    if(error==ESP_OK) assert(!strcmp(c.ssid,ssid) && !strcmp(c.password,password));
    else for(size_t i=0;i<sizeof(c);++i) assert(!((unsigned char *)&c)[i]);
}
static void expect_list(esp_err_t error,size_t n,uint8_t id,const char *const names[]) {
    direct_wifi_profile_t profiles[DIRECT_WIFI_PROFILE_MAX];
    size_t count=99; uint8_t selected=99;
    memset(profiles,0x5a,sizeof(profiles));
    assert(direct_wifi_list(profiles,&count,&selected)==error && count==n && selected==id);
    for(size_t i=0;i<count;++i) {
        assert(profiles[i].id==i && !strcmp(profiles[i].ssid,names[i]));
        for(size_t j=strlen(names[i])+1;j<sizeof(profiles[i].ssid);++j) assert(!profiles[i].ssid[j]);
    }
    for(size_t i=count;i<DIRECT_WIFI_PROFILE_MAX;++i) assert(!profiles[i].id && !profiles[i].ssid[0]);
}
static void expect_save(esp_err_t error,const char *ssid,const char *pass,uint8_t wanted) {
    direct_wifi_config_t c={0}; uint8_t id=99;
    strcpy(c.ssid,ssid); strcpy(c.password,pass);
    assert(direct_wifi_save(&c,&id)==error && id==wanted);
}
static void expect_empty(void) {
    expect_list(ESP_OK,0,DIRECT_WIFI_NO_PROFILE,NULL);
    expect_load(ESP_ERR_NOT_FOUND,NULL,NULL);
}
static void test_profiles(void) {
    const char *names[]={"Net","net","Net ","客厅 WiFi","n4","n5","n6","12345678901234567890123456789012"};
    const char *max_psk="123456789012345678901234567890123456789012345678901234567890123";
    reset();
    expect_empty();
    assert(!present && writes==0);
    assert(direct_wifi_select(DIRECT_WIFI_PROFILE_MAX)==ESP_ERR_INVALID_ARG);
    assert(direct_wifi_select(DIRECT_WIFI_NO_PROFILE)==ESP_ERR_INVALID_ARG);
    assert(!present && writes==0);
    assert(direct_wifi_select(0)==ESP_ERR_NOT_FOUND && writes==0);
    assert(direct_wifi_load(NULL)==ESP_ERR_INVALID_ARG);
    assert(direct_wifi_list(NULL,NULL,NULL)==ESP_ERR_INVALID_ARG);
    assert(direct_wifi_save(NULL,NULL)==ESP_ERR_INVALID_ARG);
    expect_save(ESP_ERR_INVALID_ARG,"","example-password",DIRECT_WIFI_NO_PROFILE);
    expect_save(ESP_ERR_INVALID_ARG,"Net","short",DIRECT_WIFI_NO_PROFILE);
    direct_wifi_config_t unterminated;
    memset(&unterminated,'x',sizeof(unterminated));
    uint8_t id;
    assert(direct_wifi_save(&unterminated,&id)==ESP_ERR_INVALID_ARG && id==DIRECT_WIFI_NO_PROFILE);
    assert(writes==0);
    expect_save(ESP_OK,names[0],"example-password",0);
    assert(have_v2 && writes==1 && commits==1);
    expect_list(ESP_OK,1,0,names);
    expect_save(ESP_OK,names[1],"another-key",1);
    expect_save(ESP_OK,names[2],"whitespace-key",2);
    expect_list(ESP_OK,3,0,names);
    expect_load(ESP_OK,names[0],"example-password");
    assert(direct_wifi_select(7)==ESP_ERR_NOT_FOUND && writes==3);
    assert(direct_wifi_select(1)==ESP_OK && writes==4 && commits==4);
    expect_load(ESP_OK,names[1],"another-key");
    expect_save(ESP_OK,names[1],"changed-key",1);
    expect_load(ESP_OK,names[1],"changed-key");
    expect_save(ESP_OK,names[0],"example-new",0);
    expect_load(ESP_OK,names[1],"changed-key");
    for(uint8_t i=3;i<DIRECT_WIFI_PROFILE_MAX;++i) expect_save(ESP_OK,names[i],max_psk,i);
    expect_list(ESP_OK,DIRECT_WIFI_PROFILE_MAX,1,names);
    unsigned previous=writes;
    expect_save(ESP_ERR_NO_MEM,"n8","no-room-password",DIRECT_WIFI_NO_PROFILE);
    assert(writes==previous);
    expect_save(ESP_OK,names[7],max_psk,7);
    assert(direct_wifi_select(7)==ESP_OK);
    expect_load(ESP_OK,names[7],max_psk);
    expect_list(ESP_OK,DIRECT_WIFI_PROFILE_MAX,7,names);
    for(uint8_t i=0;i<DIRECT_WIFI_PROFILE_MAX;++i) {
        const char *const psks[]={"example-new","changed-key","whitespace-key",max_psk,max_psk,max_psk,max_psk,max_psk};
        assert(direct_wifi_select(i)==ESP_OK);
        expect_load(ESP_OK,names[i],psks[i]);
    }
    assert(legacy_reads==2 && v1_reads==2); // only select and first save while v2 was absent
}
static void test_migration(void) {
    const char *names[]={"V1 WiFi","Next WiFi"};
    reset();
    present=true;
    legacy_ssid="Previous WiFi"; legacy_psk="example-password";
    expect_list(ESP_OK,1,0,&legacy_ssid);
    expect_load(ESP_OK,"Previous WiFi","example-password");
    assert(writes==0 && commits==0 && !have_v2);
    assert(direct_wifi_select(0)==ESP_OK && writes==1 && commits==1 && have_v2);
    legacy_ssid="Modified WiFi";
    expect_load(ESP_OK,"Previous WiFi","example-password");
    reset();
    present=have_v1=true;
    legacy_ssid="Previous WiFi"; legacy_psk="example-password";
    strcpy(v1.ssid,"V1 WiFi"); strcpy(v1.password,"V1-password");
    expect_list(ESP_OK,1,0,names);
    expect_load(ESP_OK,"V1 WiFi","V1-password");
    assert(writes==0 && legacy_reads==0);
    expect_save(ESP_OK,names[1],"Next-password",1);
    assert(writes==1 && commits==1 && legacy_reads==0);
    expect_list(ESP_OK,2,0,names);
    expect_load(ESP_OK,"V1 WiFi","V1-password");
    assert(!strcmp(v1.ssid,"V1 WiFi") && !strcmp(v1.password,"V1-password"));
    assert(direct_wifi_select(1)==ESP_OK);
    expect_load(ESP_OK,"Next WiFi","Next-password");
    reset();
    present=have_v1=true;
    legacy_ssid="Previous WiFi"; legacy_psk="example-password";
    v1_size=10; expect_empty();
    v1_size=sizeof(v1); v1_data_error=ESP_ERR_NVS_NOT_FOUND; expect_empty();
    v1_data_error=ESP_OK; expect_empty();
    v1_error=ESP_ERR_NVS_TYPE_MISMATCH; expect_empty();
    assert(!legacy_reads && !writes);
    v1_error=ESP_OK; have_v1=false;
    legacy_psk=NULL; expect_empty();
    legacy_psk="short"; expect_empty();
    legacy_error=ESP_ERR_NVS_TYPE_MISMATCH; expect_empty();
    legacy_error=ESP_ERR_NVS_INVALID_LENGTH; expect_empty();
    expect_save(ESP_OK,names[1],"Next-password",0);
    expect_load(ESP_OK,"Next WiFi","Next-password");
}
static void expect_error(esp_err_t error) {
    unsigned write_count=writes, commit_count=commits;
    expect_list(error,0,DIRECT_WIFI_NO_PROFILE,NULL);
    expect_load(error,NULL,NULL);
    expect_save(error,"new","example-password",DIRECT_WIFI_NO_PROFILE);
    assert(direct_wifi_select(0)==error);
    assert(writes==write_count && commits==commit_count);
}
static void test_errors(void) {
    reset();
    init_error=ESP_ERR_NOT_SUPPORTED; expect_error(init_error);
    init_error=ESP_OK; open_error=ESP_ERR_TIMEOUT; expect_error(open_error);
    open_error=ESP_OK; present=have_v1=true;
    strcpy(v1.ssid,"Fallback"); strcpy(v1.password,"fallback123");
    v1_error=ESP_FAIL; expect_error(v1_error);
    v1_error=ESP_OK; v1_data_error=ESP_ERR_TIMEOUT; expect_error(v1_data_error);
    v1_data_error=ESP_OK; have_v1=false; legacy_error=ESP_ERR_TIMEOUT; expect_error(legacy_error);
    legacy_error=ESP_OK; have_v1=true;
    expect_save(ESP_OK,"new","example-password",1);
    unsigned fallback_reads=v1_reads+legacy_reads;
    v2_error=ESP_ERR_NVS_TYPE_MISMATCH; expect_error(ESP_ERR_INVALID_STATE);
    v2_error=ESP_ERR_TIMEOUT; expect_error(v2_error);
    v2_error=ESP_OK; v2_data_error=ESP_ERR_NVS_NOT_FOUND; expect_error(ESP_ERR_INVALID_STATE);
    v2_data_error=ESP_ERR_TIMEOUT; expect_error(v2_data_error);
    v2_data_error=ESP_OK; v2_size--; expect_error(ESP_ERR_INVALID_STATE);
    v2_size+=2; expect_error(ESP_ERR_INVALID_STATE);
    v2_size--; stored[VERSION_OFFSET]=99; expect_error(ESP_ERR_INVALID_STATE);
    stored[VERSION_OFFSET]=2; stored[SELECTED_OFFSET]=7; expect_error(ESP_ERR_INVALID_STATE);
    stored[SELECTED_OFFSET]=DIRECT_WIFI_NO_PROFILE; expect_error(ESP_ERR_INVALID_STATE);
    stored[SELECTED_OFFSET]=0; stored[USED_OFFSET]=0; expect_error(ESP_ERR_INVALID_STATE);
    stored[USED_OFFSET]=3;
    unsigned char *second=stored+SLOTS_OFFSET+sizeof(direct_wifi_config_t);
    memset(second,'x',33); expect_error(ESP_ERR_INVALID_STATE);
    strcpy((char *)second,"Fallback"); expect_error(ESP_ERR_INVALID_STATE);
    memset(second,0,33); strcpy((char *)second,"new");
    assert(v1_reads+legacy_reads==fallback_reads);
    unsigned before=writes, committed=commits;
    set_error=ESP_ERR_TIMEOUT;
    expect_save(set_error,"new","another-password",DIRECT_WIFI_NO_PROFILE);
    assert(direct_wifi_select(1)==set_error && writes==before+2 && commits==committed);
    set_error=ESP_OK; commit_error=ESP_FAIL;
    expect_save(commit_error,"new","another-password",DIRECT_WIFI_NO_PROFILE);
    assert(direct_wifi_select(1)==commit_error && writes==before+4 && commits==committed+2);
    expect_load(ESP_OK,"Fallback","fallback123");
    commit_error=ESP_OK;
    assert(direct_wifi_select(1)==ESP_OK);
    expect_load(ESP_OK,"new","example-password");
}
int main(void) {
    test_parse(); test_profiles(); test_migration(); test_errors();
    puts("PASS: strict JSON, 8 stable IDs, exact SSID updates, selection, full store, migration and storage failures (mock NVS)");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cjson', type=Path, default=PROJECT/'managed_components'/'espressif__cjson')
    cjson = parser.parse_args().cjson.resolve()
    if not (cjson/'cJSON.c').is_file():
        cjson /= 'cJSON'
    if not (cjson/'cJSON.c').is_file():
        parser.error('Supply the cJSON source directory from an ESP-IDF build')
    provider = runpy.run_path(str(PORT/'test-provider.py'))
    with tempfile.TemporaryDirectory(prefix='flashduck-wifi-host-') as d:
        root = Path(d)
        headers = provider['HEADERS'] | {
            'nvs.h': NVS,
            'nvs_flash.h': '#include "esp_err.h"\nesp_err_t nvs_flash_init_partition(const char *);',
        }
        for name, data in headers.items():
            (root/name).write_text(data)
        # Reuse the provider fixture's transport and text-validator stubs, but
        # run the production strict JSON parser and Wi-Fi persistence code.
        provider_fixture = provider['HARNESS'].replace('int main(void)', 'int provider_test_main(void)', 1)
        provider_fixture = provider_fixture.rstrip().removesuffix('}') + 'return 0;\n}\n'
        (root/'provider_fixture.c').write_text(provider_fixture)
        (root/'harness.c').write_text('#include <assert.h>\n#include <stdbool.h>\n#include <stdio.h>\n#include <string.h>\n' + HARNESS)
        binary = root/'test-wifi'
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-D_POSIX_C_SOURCE=200809L',
                        '-Wall', '-Wextra', '-Werror', '-I', str(root), '-I', str(PORT), '-I', str(PORT/'include'),
                        '-I', str(PORT/'upstream/main'), '-I', str(cjson), '-I', str(PROJECT/'main'),
                        str(root/'harness.c'), str(root/'provider_fixture.c'), str(PROJECT/'main'/'direct_wifi.c'),
                        str(cjson/'cJSON.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
