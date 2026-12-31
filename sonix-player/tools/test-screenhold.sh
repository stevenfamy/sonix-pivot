#!/bin/sh
# Who keeps the screen on: each file for itself; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-screenhold-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. -c tests/screenhold-test.c -o "$test_dir/one.o"
${CC:-cc} -Wall -Wextra -I. -DOTHER_FILE -c tests/screenhold-test.c -o "$test_dir/other.o"
${CC:-cc} "$test_dir/one.o" "$test_dir/other.o" -o "$test_dir/test"
"$test_dir/test"
