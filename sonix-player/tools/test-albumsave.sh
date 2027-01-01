#!/bin/sh
# Where album covers are saved and where not; no network, LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-albumsave-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -g ${TEST_CFLAGS:-} -I. tests/albumsave-test.c -o "$test_dir/test"
mkdir "$test_dir/card"
"$test_dir/test" "$test_dir/card"
