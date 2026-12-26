#!/bin/sh
# Builds and runs the script language tests on this computer, with memory checks.
set -e
cd "$(dirname "$0")/.."
out=${TMPDIR:-/tmp}/esp_engine_script_test
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Imain -Iport/win/shim tests/script_test.c main/script.c -lm -o "$out"
"$out" "$@"
