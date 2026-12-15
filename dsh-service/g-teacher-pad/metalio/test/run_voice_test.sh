#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 || ( $# -eq 2 && $2 != --with-page && $2 != --header-nav-only && $2 != --context-only ) ]]; then
    printf 'Usage: bash %s /path/to/patched/firmware [--with-page|--header-nav-only|--context-only]\n' "$0" >&2
    exit 2
fi

test_dir=$(cd -- "$(dirname -- "$0")" && pwd -P)
firmware=$(cd -- "$1" && pwd -P)
screen="$firmware/main/display/screen"
home="$screen/home_screen"

# Source lives next to firmware headers; stage only the unmodified translation
# unit to allow the test includes to shadow Application and ESP-IDF headers.
# Production voice/audio/DR01/BOOT interface headers still come from firmware.
work=$(mktemp -d /tmp/g-teacher-voice-test.XXXXXXXX)
work=$(cd -- "$work" && pwd -P)
cleanup() {
    if [[ "$work" =~ ^(/private)?/tmp/g-teacher-voice-test\.[[:alnum:]]{8}$ && -d "$work" && ! -L "$work" ]]; then
        rm -rf -- "$work"
    fi
}
ulimit -c 0
trap cleanup EXIT

flags=(-std=c++17 -Wall -Wextra -Werror -pedantic -g -O1 -UNDEBUG
       -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -pthread)
run_page_test() {
    "${CXX:-c++}" "${flags[@]}" -I "$test_dir/stubs" -I "$home" -I "$screen" \
        "$home/g_teacher_screen.cc" "$test_dir/page_test.cc" -o "$work/page_test"
    "$work/page_test" "$@"
}
if [[ ${2:-} == --header-nav-only ]]; then
    run_page_test --header-nav-only
    exit 0
fi

read -r -a opus_cflags <<< "$(pkg-config --cflags opus)"
read -r -a opus_libs <<< "$(pkg-config --libs opus)"
cp -- "$home/g_teacher_voice.cc" "$work/g_teacher_voice.cc"
"${CXX:-c++}" "${flags[@]}" -DESP_PLATFORM \
    -I "$test_dir/voice_stubs" -I "$home" -I "$screen" \
    "${opus_cflags[@]}" "$work/g_teacher_voice.cc" "$test_dir/voice_test.cc" "${opus_libs[@]}" -o "$work/voice_test"
if [[ ${2:-} == --context-only ]]; then
    "$work/voice_test" --context-only
    exit 0
fi
"$work/voice_test"

if [[ ${2:-} == --with-page ]]; then
    run_page_test
fi
