#!/usr/bin/env bash
set -euo pipefail
D=$(cd -- "$(dirname -- "$0")" && pwd -P)
H=$(cd -- "${1:?firmware required}/main/display/screen/home_screen" && pwd -P)
T=$(mktemp -d /tmp/gt-pair-state.XXXXXXXX)
T=$(cd -- "$T" && pwd -P)
cleanup() { if [[ "$T" =~ ^(/private)?/tmp/gt-pair-state\.[[:alnum:]]{8}$ && -d "$T" && ! -L "$T" ]]; then rm -rf -- "$T"; fi; }
trap cleanup EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -UNDEBUG -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -pthread \
  -I"$D/stubs" -I"$D/../test/voice_stubs" -I"$D/../dr01-test/stubs" -I"$H" -I"$H/.." "$H/g_teacher_pairing.cc" "$D/state_test.cc" -o "$T/test"
"$T/test"
"$T/test" restart
"$T/test" corrupt
