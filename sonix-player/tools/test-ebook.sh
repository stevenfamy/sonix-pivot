#!/bin/sh
# The ebook engine over a book made for it, and its bookmarks; no display.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-ebook-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
python3 tests/create-ebook-fixture.py "$test_dir/book.epub"
${CC:-cc} -std=gnu11 -fsanitize=address,undefined -Wall -Wextra -I. tests/ebook-test.c src/system/ebook/*.c src/system/core/config.c -o "$test_dir/test"
"$test_dir/test" "$test_dir/book.epub" "$test_dir"
