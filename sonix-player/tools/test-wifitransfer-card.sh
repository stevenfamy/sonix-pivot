#!/bin/sh
# The card leaving for a computer while the Wi-Fi transfer is on. Mounts things
# and kills programs by name, so only as root in a container of its own:
#   docker run --rm --cap-add SYS_ADMIN --security-opt apparmor=unconfined \
#     -v "$PWD":/src:ro -w /src sonix-build sh tools/test-wifitransfer-card.sh
set -eu
cd "$(dirname "$0")/.."
[ -f /.dockerenv ] || { echo "only inside a container"; exit 1; }
test_dir=$(mktemp -d)
${CC:-cc} -Wall -Wextra -D_GNU_SOURCE -I. tests/wifitransfer-card-test.c -o "$test_dir/test" "$@" -lpthread
"$test_dir/test"
