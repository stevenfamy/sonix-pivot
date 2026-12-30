#!/bin/sh
# A game's name split from its region; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-gbname-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -fsanitize=address,undefined -I. tests/gbname-test.c -o "$test_dir/test"
"$test_dir/test"
