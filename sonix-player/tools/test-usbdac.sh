#!/bin/sh
# USB DAC mode being turned on, off and refused, against a gadget in a folder of
# its own. Takes about twenty seconds: the wait for a missing device is real.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/sonix-usbdac-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
# headers of ALSA and LVGL are asked for along the way, and not needed here
mkdir "$test_dir/alsa" "$test_dir/lvgl" "$test_dir/usb"
: > "$test_dir/alsa/asoundlib.h"
echo "typedef struct d lv_display_t; typedef struct t lv_timer_t;" > "$test_dir/lvgl/lvgl.h"
${CC:-cc} -std=gnu11 -Wall -I. -I"$test_dir" ${CFLAGS:-} tests/usbdac-test.c -lpthread -o "$test_dir/test"
"$test_dir/test" "$test_dir/usb" 2>/dev/null | grep -E '^(ok|WRONG|[0-9]+ wrong)'
