#!/bin/sh
# Which line of the lyrics shows when; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-lyrics-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/lyrics-test.c src/system/library/cue.c -o "$test_dir/test"
"$test_dir/test" "$test_dir"
