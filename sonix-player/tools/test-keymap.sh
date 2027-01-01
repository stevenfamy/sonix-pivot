#!/bin/sh
# The names the buttons' jobs are saved under; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-keymap-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/keymap-test.c -o "$test_dir/test"
"$test_dir/test"
