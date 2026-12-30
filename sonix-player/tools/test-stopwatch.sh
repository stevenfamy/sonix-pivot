#!/bin/sh
# The stopwatch's counting, laps and figures; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-stopwatch-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/stopwatch-test.c -o "$test_dir/test"
"$test_dir/test"
