#!/bin/sh
# Pure playback sampler checks, and the reading of a large history beside the
# interface, without audio hardware or a display.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-stats-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I. tests/listeningstats-playcount-test.c -pthread -o "$test_dir/playcount"
"$test_dir/playcount"
# audio.h is transitively included but this test uses no ALSA types or calls.
mkdir -p "$test_dir/include/alsa"
touch "$test_dir/include/alsa/asoundlib.h"
case $(uname -s) in
    Darwin) platform_flags='-Dst_mtim=st_mtimespec -Wl,-dead_strip -Wl,-undefined,dynamic_lookup' ;;
    *) platform_flags='-Wl,--gc-sections' ;;
esac
${CC:-cc} ${TEST_CFLAGS:-} -O1 -ffunction-sections -fdata-sections -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE=1 \
    -I"$test_dir/include" -I. -Ilvgl $platform_flags tests/listeningstats-lock-test.c \
    src/system/db/sqlite3_impl.c -lpthread -lm -o "$test_dir/lock"
"$test_dir/lock" "$test_dir/library.db"
