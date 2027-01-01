#!/bin/sh
# Names and answers of the artist photo search; no network, LVGL or device needed.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-artistphoto-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
${CC:-cc} -Wall -Wextra -DMUSICBRAINZ_PACE_MS=0 -I. tests/artistphoto-test.c -o "$test_dir/test"
"$test_dir/test"
