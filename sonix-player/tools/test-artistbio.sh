#!/bin/sh
# Who a biography is about, how the answers are read and what is kept; no network, LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-artistbio-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -fsanitize=address,undefined -DMUSICBRAINZ_PACE_MS=0 -I. tests/artistbio-test.c src/system/core/json.c src/system/core/md5.c \
	src/system/library/deezer.c -o "$test_dir/test"
TEST_DIR="$test_dir" "$test_dir/test"
