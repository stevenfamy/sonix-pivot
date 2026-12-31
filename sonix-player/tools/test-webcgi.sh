#!/bin/sh
# The code of the Wi-Fi transfer; no web server or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-webcgi-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O1 -g -fsanitize=address,undefined -Wall -Wextra -D_GNU_SOURCE -I. tests/webcgi-test.c -o "$test_dir/test"
"$test_dir/test"
