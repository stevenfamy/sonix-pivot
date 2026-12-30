#!/bin/sh
# Downloading all missing lyrics and photos; no network, LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-fetchall-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -g ${TEST_CFLAGS:-} -I. tests/fetchall-test.c -lpthread -o "$test_dir/test"
mkdir "$test_dir/card"
"$test_dir/test" "$test_dir/card"
