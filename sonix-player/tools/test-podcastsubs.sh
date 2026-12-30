#!/bin/sh
# Following podcasts from a file, against a database in a folder of its own.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-podcastsubs-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -std=gnu11 -w -I. tests/podcastsubs-test.c src/system/db/sqlite3_impl.c -lm -lpthread -o "$test_dir/test"
mkdir "$test_dir/card"
"$test_dir/test" "$test_dir/card"
