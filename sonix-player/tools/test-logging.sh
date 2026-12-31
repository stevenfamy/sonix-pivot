#!/bin/sh
# How large the player's log gets, held in memory and on the card. Linux.
set -eu
[ "$(uname)" = Linux ] || { echo "skipped: Linux only"; exit 0; }
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-logging-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -Wall -I. tests/logging-test.c -lpthread -o "$test_dir/test"
"$test_dir/test" "$test_dir"
