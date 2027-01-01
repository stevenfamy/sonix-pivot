#!/bin/sh
# What a Game Boy game saves, with the real core and a cartridge built by the
# test; no LVGL library, sound or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-gbsave-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
mkdir "$test_dir/obj" "$test_dir/card"
# radio.h and power.h include it; nothing here draws.
flags="-O1 -g ${TEST_CFLAGS:-} -DGB_CORE=1 -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE=1 -I. -Ilvgl"
find src/gb -name '*.cpp' | xargs -P 4 -I{} sh -c '${0} -c "$1" -o "$2/obj/$(basename "$1" .cpp).o" \
    '"$flags"' -DGEARBOY_DISABLE_DISASSEMBLER -fno-exceptions -fno-rtti -w -Isrc/gb/core -Isrc/gb/miniz' "${CXX:-c++}" {} "$test_dir"
for file in src/system/gearboy/gearboy.c src/system/gearboy/gbdb.c $(find src/gb -name '*.c') tests/gbsave-test.c; do
    ${CC:-cc} -Wall -Wextra $flags -c "$file" -o "$test_dir/obj/$(basename "$file" .c).c.o"
done
${CXX:-c++} ${TEST_CFLAGS:-} "$test_dir"/obj/*.o -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$test_dir/card"
