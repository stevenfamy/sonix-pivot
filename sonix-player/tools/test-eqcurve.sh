#!/bin/sh
# The equaliser's curve and the preset in use; no LVGL library or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-eqcurve-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -I. tests/eqcurve-test.c -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$test_dir"
