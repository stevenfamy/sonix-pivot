#!/bin/sh
# One song into the next: where, how long, on the beat; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-blend-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O2 -g -fsanitize=address,undefined -Wall -Wextra -I. tests/blend-test.c src/system/audio/blend.c -lm -o "$test_dir/test"
"$test_dir/test"
