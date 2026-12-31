#!/bin/sh
# The chapter marks of an MP3, from a tag written by the test.
set -eu
cd "$(dirname "$0")/.."
binary=$(mktemp "${TMPDIR:-/tmp}/sonix-id3chap-test.XXXXXX")
trap 'rm -f "$binary"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -I. tests/id3chap-test.c -o "$binary"
"$binary"
