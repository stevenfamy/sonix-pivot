#!/bin/sh
# An equaliser for each output: what is kept, what comes back and what is heard;
# no LVGL library or device needed. The log must not hold an address.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-eqoutputs-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -O1 -g -fsanitize=address,undefined -Wall -Wextra -I. tests/eqoutputs-test.c \
    -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$test_dir" > "$test_dir/out" 2> "$test_dir/log" || {
    grep -v '^eq: ' "$test_dir/log"
    exit 1
}
if grep -i 'AA:BB' "$test_dir/out" "$test_dir/log"; then
    echo "an address in the log"
    exit 1
fi
cat "$test_dir/out" | grep -v '^config: '
