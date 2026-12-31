#!/bin/sh
# Changing station while the one before does not answer; no network, ALSA or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-radio-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
mkdir "$test_dir/alsa"
echo 'typedef struct _snd_pcm snd_pcm_t;' > "$test_dir/alsa/asoundlib.h"
${CC:-cc} -std=gnu11 -w -g -fsanitize=${SANITIZE:-address} -I. -I"$test_dir" tests/radio-test.c src/system/net/http.c src/system/net/hls.c \
	src/system/db/sqlite3_impl.c -lm -lpthread -lresolv -o "$test_dir/test"
"$test_dir/test"
