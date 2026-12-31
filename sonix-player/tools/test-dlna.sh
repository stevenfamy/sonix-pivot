#!/bin/sh
# What a phone pushes over DLNA: no card, too big, skipped; no network or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-dlna-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -w -g -fsanitize=${SANITIZE:-address} -I. tests/dlna-test.c src/system/net/http.c src/system/decode/growfile.c \
	-lpthread -lresolv -o "$test_dir/test"
"$test_dir/test" "$test_dir"
