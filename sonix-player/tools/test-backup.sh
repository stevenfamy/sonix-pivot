#!/bin/sh
# A backup made, put back, damaged and interrupted; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-backup-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -w -g -I. tests/backup-test.c src/system/core/sha256.c src/system/library/filetree.c \
	src/system/db/sqlite3_impl.c -lm -lpthread -o "$test_dir/test"
"$test_dir/test" "$test_dir"
