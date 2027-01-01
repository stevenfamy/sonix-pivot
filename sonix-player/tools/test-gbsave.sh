#!/bin/sh
# What a Game Boy game saves, and how much RAM a cartridge has, with the real
# core and cartridges built by the tests; no LVGL library, sound or device
# needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-gbsave-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
mkdir "$test_dir/obj" "$test_dir/card"
# radio.h and power.h include it; nothing here draws.
flags="-O1 -g -fsanitize=address ${TEST_CFLAGS:-} -DGB_CORE=1 -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE=1 -I. -Ilvgl"
find src/gb -name '*.cpp' | xargs -P 4 -I{} sh -c '${0} -c "$1" -o "$2/obj/$(basename "$1" .cpp).o" \
    '"$flags"' -DGEARBOY_DISABLE_DISASSEMBLER -fno-exceptions -fno-rtti -w -Isrc/gb/core -Isrc/gb/miniz' "${CXX:-c++}" {} "$test_dir"
for file in src/system/gearboy/gearboy.c src/system/gearboy/gbdb.c $(find src/gb -name '*.c'); do
    ${CC:-cc} -Wall -Wextra $flags -c "$file" -o "$test_dir/obj/$(basename "$file" .c).c.o"
done
for test in gbramsize gbsave; do
    ${CC:-cc} -Wall -Wextra $flags -c "tests/$test-test.c" -o "$test_dir/$test.o"
    libs=$(ls "$test_dir"/obj/*.o)
    [ $test = gbsave ] || libs=$(ls "$test_dir"/obj/*.o | grep -v '/gearboy.c.o\|/gbdb.c.o')
    ${CXX:-c++} -fsanitize=address "$test_dir/$test.o" $libs -lpthread -lm -o "$test_dir/$test"
    "$test_dir/$test" "$test_dir/card"
    rm -rf "$test_dir/card"
    mkdir "$test_dir/card"
done
