#!/bin/sh
# What the Bluetooth log leaves out. Linux: it needs a pseudo-terminal's names.
set -eu
[ "$(uname)" = Linux ] || { echo "skipped: Linux only"; exit 0; }
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-btlog-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -Wall -I. tests/btlog-test.c -lpthread -o "$test_dir/test"
"$test_dir/test"
