#!/usr/bin/env python3
"""Verify a completed DuckClaw/Hotspot ELF & source lineage; never opens USB."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def check(test, why):
    if not test:
        raise ValueError(why)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('build', type=Path, help='ESP-IDF build directory (including compiler database and ELF)')
    p.add_argument('--chromecast-legacy', action='store_true', help='expect the opt-in Chromecast compatibility image')
    args = p.parse_args()
    build = args.build.resolve()
    project = Path(json.loads((build / 'project_description.json').read_text())['project_path']).resolve()
    component = project / 'components/duck_agent_port'
    upstream = component / 'upstream'
    manifest = {name: digest for digest, name in (line.split('  ', 1) for line in (component / 'upstream.sha256').read_text().splitlines())}
    files = {str(f.relative_to(upstream)) for f in upstream.rglob('*') if f.is_file()}
    check(files == manifest.keys() and 'LICENSE' in files, 'incomplete or unexpected upstream distribution')
    for name, digest in manifest.items():
        check(hashlib.sha256((upstream / name).read_bytes()).hexdigest() == digest, f'upstream hash mismatch: {name}')

    config = json.loads((build / 'config/sdkconfig.json').read_text())
    check(config['ESP_WIFI_ENABLED'] and config.get('BT_ENABLED') and config.get('BT_NIMBLE_ENABLED') and
          config.get('ESP_COEX_SW_COEXIST_ENABLE'),
          'requires Wi-Fi + NimBLE + software coexistence for AI-mode BLE remote control')
    check(config.get('BT_NIMBLE_ROLE_OBSERVER') and config.get('BT_NIMBLE_ROLE_PERIPHERAL') and
          config.get('BT_NIMBLE_ROLE_CENTRAL') and config.get('BT_NIMBLE_GATT_CLIENT'),
          'Chromecast requires central and GATT client alongside FlashDuck peripheral')
    check(config.get('BT_NIMBLE_MAX_CONNECTIONS') == 2 and config.get('BT_NIMBLE_NVS_PERSIST') and
          config.get('BT_NIMBLE_SM_SC_ONLY') == 1 and config.get('BT_NIMBLE_SM_LVL') == 3 and
          config.get('BT_NIMBLE_SM_SC') and not config.get('BT_NIMBLE_SM_SC_DEBUG_KEYS') and
          not config.get('BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION'),
          'BLE requires two slots, persistent keys, peripheral Secure Connections and no automatic bond deletion')
    check(bool(config.get('BT_NIMBLE_SM_LEGACY')) == args.chromecast_legacy,
          'Legacy SMP must match the explicit Chromecast compatibility build selection')
    check(config.get('MBEDTLS_CERTIFICATE_BUNDLE') and config.get('MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY'),
          'verified TLS requires the CA bundle and cross-signed path support')
    check(not config.get('ESP_TLS_INSECURE') and not config.get('MBEDTLS_ALLOW_WEAK_CERTIFICATE_VERIFICATION'),
          'TLS must not permit disabling verification or weakening it')
    check(config.get('MBEDTLS_EXTERNAL_MEM_ALLOC') and not config.get('MBEDTLS_INTERNAL_MEM_ALLOC') and
          config.get('MBEDTLS_SSL_IN_CONTENT_LEN') == 16384 and
          not any(config.get(f'MBEDTLS_HARDWARE_{name}') for name in ('SHA', 'MPI', 'AES')),
          'TLS must keep 16 KiB receive records and use the software crypto PSRAM allocator')
    check(config.get('FREERTOS_TASK_CREATE_ALLOW_EXT_MEM'), 'Opus requires PSRAM task stacks')
    compiled = set()
    for row in json.loads((build / 'compile_commands.json').read_text()):
        compiled.add((Path(row['directory']) / row['file']).resolve())
    check({f.relative_to(upstream) for f in compiled if f.is_relative_to(upstream)} == {Path('main/bus/message_bus.c')},
          'only message_bus.c is compiled unchanged from vendor directory')
    with tempfile.TemporaryDirectory() as tmp:
        adapted = Path(tmp) / 'core.c'
        subprocess.run([sys.executable, str(component / 'prepare_core.py'), str(upstream / 'main/agent/agent_loop.c'), str(adapted)], check=True)
        expected = adapted.read_bytes()
        check(any(f.is_relative_to(build) and f.suffix == '.c' and f.is_file() and f.stat().st_size == len(expected)
                  and f.read_bytes() == expected for f in compiled), 'verified adapted DuckClaw agent loop was not compiled')
    nm_line = re.search(r'^CMAKE_NM:FILEPATH=(.+)$', (build / 'CMakeCache.txt').read_text(), re.M)
    check(nm_line, 'no target nm in CMake cache')
    output = subprocess.check_output([nm_line[1], '--defined-only', str(build / 'flashduck_direct.elf')], text=True)
    symbols = {ln.split()[-1] for ln in output.splitlines() if ln.split()}
    # Presence of both parsed sources AND reachable linked symbols matters: a compiled
    # library but no app references would otherwise be dropped via --gc-sections.
    required = {'agent_loop_start', 'message_bus_init', 'message_bus_pop_inbound', 'llm_chat_tools', 'direct_voice_start'}
    check(required <= symbols, f'missing referenced executable symbols: {sorted(required - symbols)}')
    required |= {'direct_ble_start', 'direct_ble_connect_chromecast', 'direct_ble_chromecast_search_view',
                 'ble_gap_connect', 'ble_gattc_disc_svc_by_uuid', '__wrap_ble_store_config_init',
                 'direct_app_remote_action', 'direct_app_remote_move',
                 'direct_app_remote_drive', 'direct_app_remote_control_lost',
                 'direct_app_remote_chromecast_stop',
                 'direct_gait_plan_init', 'direct_gait_joint_angle',
                 'direct_gait_neck_pulse', 'direct_gait_limit_angle',
                 'direct_turn_offer_remote_voice',
                 'direct_cc_input_start', 'direct_cc_input_receive', 'direct_cc_input_reset',
                 'direct_chromecast_atvv_feed', 'direct_turn_begin_remote_capture', 'direct_turn_end_remote_capture'}
    check(required <= symbols, f'missing BLE remote executable symbols: {sorted(required - symbols)}')
    if config.get('BT_NIMBLE_STATIC_TO_DYNAMIC'):
        # The application referencing the wrapper is not sufficient: SDK
        # privacy startup (and reset) must also resolve its call to it.
        link_map = (build / 'flashduck_direct.map').read_text()
        check(re.search(r'^__wrap_ble_store_config_init[ \t]+.*\n(?:[ \t]+[^\n]+\n)*?'
                        r'[ \t]+[^\n]*\(ble_hs_pvcy\.c\.obj\)$', link_map, re.M),
              'NimBLE privacy startup bypasses the bond-store guard')
    codec = {'duck_opus_encode_turn', 'esp_opus_enc_process', 'xTaskCreatePinnedToCoreWithCaps',
             'vTaskDeleteWithCaps', 'esp_mbedtls_mem_calloc'}
    check(codec <= symbols, f'missing codec or TLS memory executable symbols: {sorted(codec - symbols)}')
    forbidden = {'otto_init', 'otto_home', 'ota_manager_init', 'direct_ble_poll'}
    check(not (symbols & forbidden), f'unexpected legacy control surfaces: {sorted(symbols & forbidden)}')
    print(f'PASS: {len(files)} pinned DuckClaw source/license files; Agent, AI-mode NimBLE remote and TLS trust linked')


if __name__ == '__main__':
    main()
