#!/bin/sh
# A song at another sample rate; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-resample-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O2 -g -fsanitize=address,undefined -Wall -Wextra -I. tests/resample-test.c src/system/decode/resample.c -lm -o "$test_dir/test"
"$test_dir/test"
