#!/bin/sh
# Copying and deleting whole folders; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-filetree-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -D_GNU_SOURCE -I. tests/filetree-test.c src/system/library/filetree.c -o "$test_dir/test"
"$test_dir/test" "$test_dir"
