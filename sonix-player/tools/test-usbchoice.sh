#!/bin/sh
# What a cable to a computer is for while ADB is on; no USB or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-usbchoice-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O2 -g -fsanitize=address,undefined -Wall -Wextra -I. tests/usbchoice-test.c -o "$test_dir/test"
"$test_dir/test"
