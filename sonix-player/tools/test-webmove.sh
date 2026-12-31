#!/bin/sh
# Renaming on the Wi-Fi transfer's page; no web server or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-webmove-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O1 -g -fsanitize=address,undefined -Wall -Wextra -D_GNU_SOURCE -I. tests/webmove-test.c -lpthread -o "$test_dir/test"
"$test_dir/test"
