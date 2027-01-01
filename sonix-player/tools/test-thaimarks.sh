#!/bin/sh
# Where fonts.c puts the Thai marks; no LVGL, font or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-thaimarks-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
sed -n '/^static bool thai_glyph_dsc(.*{$/,/^}/p' src/gui/fonts/fonts.c > "$test_dir/thai.inc"
${CC:-cc} -Wall -Wextra -I"$test_dir" tests/thaimarks-test.c -o "$test_dir/test"
"$test_dir/test"
