#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")" && pwd -P)
fw=$(cd -- "${1:?usage: run.sh PATCHED_FIRMWARE}" && pwd -P)
bin=$(mktemp "${TMPDIR:-/tmp}/checklist-http.XXXXXXXX")
trap 'unlink "$bin"' EXIT
"${CXX:-clang++}" -std=c++17 -O1 -UNDEBUG -fsanitize=address,undefined \
    -I "$root/stubs" -I "$fw/main" -I "$fw/main/display/screen/task_screen" \
    "$root/checklist_http.cc" -o "$bin"
"$bin"
