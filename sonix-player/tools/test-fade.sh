#!/bin/sh
# How loud a buffer is at the ends of a track; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-fade-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/fade-test.c -o "$test_dir/test"
"$test_dir/test"
