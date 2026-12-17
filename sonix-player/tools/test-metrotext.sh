#!/bin/sh
# Pure string checks for the Metro home screen; no LVGL, device or ALSA needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-metrotext-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/metrotext-test.c -o "$test_dir/test"
"$test_dir/test"
