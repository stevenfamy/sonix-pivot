#!/bin/sh
# What is written down about the battery and the estimate made of it; no device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-batterylog-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. -fsanitize=address,undefined tests/batterylog-test.c -o "$test_dir/test"
"$test_dir/test" "$test_dir"
