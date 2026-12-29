#!/bin/sh
# The audiobook lists' SQL against a database in memory.
set -eu
cd "$(dirname "$0")/.."
binary=$(mktemp "${TMPDIR:-/tmp}/sonix-audiobookdb-test.XXXXXX")
trap 'rm -f "$binary"' EXIT
${CC:-cc} -std=gnu11 -w -I. tests/audiobookdb-test.c src/system/db/sqlite3_impl.c -lm -lpthread -o "$binary"
"$binary"
