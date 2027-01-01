#!/bin/sh
# The level of the equalisers and MSEB: nothing clips, nothing is turned down
# for no reason; no LVGL library or device needed. "report" only measures.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-eqlevel-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O2 -Wall -Wextra -I. tests/eqlevel-test.c -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$@" 2> "$test_dir/log" || {
    grep -v '^eq: ' "$test_dir/log"
    exit 1
}
