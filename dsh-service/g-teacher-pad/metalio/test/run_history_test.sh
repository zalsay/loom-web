#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
home=$(cd "${1:?provide patched firmware tree}/main/display/screen/home_screen" && pwd -P)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
ulimit -c 0
flags=(-std=c++17 -Wall -Wextra -Werror -pedantic -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined)
"${CXX:-c++}" "${flags[@]}" -I "$home" "$home/g_teacher_history.cc" "$here/history_storage_test.cc" -o "$work/store"
if [[ ${2:-} == --context-only ]]; then
  "$work/store" "$work" --context-only
  exit 0
fi
"$work/store" "$work"
"${CXX:-c++}" "${flags[@]}" -I "$here/stubs" -I "$home" -I "$home/.." \
  "$home/g_teacher_screen.cc" "$here/page_test.cc" -o "$work/page"
"$work/page" --history-only
