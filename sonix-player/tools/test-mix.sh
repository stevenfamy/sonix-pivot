#!/bin/sh
# What a mix goes on with; no device, card, or ALSA runtime needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-mix-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
# audio.h is transitively included but this test uses no ALSA types or calls.
mkdir -p "$test_dir/include/alsa"
touch "$test_dir/include/alsa/asoundlib.h"
case $(uname -s) in
    Darwin) platform_flags='-Dst_mtim=st_mtimespec -Wl,-dead_strip -Wl,-undefined,dynamic_lookup' ;;
    *) platform_flags='-Wl,--gc-sections' ;;
esac
${CC:-cc} ${TEST_CFLAGS:-} -O1 -ffunction-sections -fdata-sections -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE=1 \
    -I"$test_dir/include" -I. -Ilvgl $platform_flags tests/mix-test.c src/system/playback/mix.c src/system/playback/playlist.c src/system/library/cue.c \
    src/system/db/sqlite3_impl.c -lpthread -lm -o "$test_dir/test"
"$test_dir/test" "$test_dir"
