#!/bin/sh
# What the equalisers write to the card, and AutoEq's cache; no LVGL library,
# network or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-eqfiles-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
case $(uname -s) in
    Darwin) platform_flags='-Wl,-dead_strip -Wl,-undefined,dynamic_lookup' ;;
    *) platform_flags='-Wl,--gc-sections' ;;
esac
${CC:-cc} -O1 -Wall -ffunction-sections -fdata-sections -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE=1 -I. -Ilvgl \
    $platform_flags tests/eqfiles-test.c -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$test_dir"
