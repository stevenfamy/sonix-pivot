#!/bin/sh
# The pixel loops of the Metro page motion; no LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-flipmap-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -g -fsanitize=address,undefined -I. tests/flipmap-test.c -o "$test_dir/test" -lm
"$test_dir/test"
