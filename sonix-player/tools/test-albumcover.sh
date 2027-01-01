#!/bin/sh
# Which album on Deezer is the one on the card; no network, LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-albumcover-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -g ${TEST_CFLAGS:-} -I. tests/albumcover-test.c -o "$test_dir/test"
"$test_dir/test"
