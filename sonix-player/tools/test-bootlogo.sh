#!/bin/bash
# The boot script's reading of the marker, against the names in bootlogo.c.
# bash, or the device's own busybox sh: the script cuts strings as only they do.
set -eu
export LC_ALL=C # [a-f] is those six letters only, as on the device
cd "$(dirname "$0")/.."
script=../sonix-packer/assets/R1/etc/init.d/S11jpeg_display_shell
# only the function: the script itself starts the display
eval "$(sed -n '/^read_marker()/,/^}/p' "$script")"
MARKER_DEV=/dev/null
nanddump() { printf '%s' "$flash"; }

failed=0
check() { # marker, accent, custom
	flash=$1 accent=blue custom=0
	read_marker
	[ "$accent $custom" = "$2 $3" ] && return
	echo "WRONG: '$1' gives $accent $custom, not $2 $3"
	failed=1
}

names=$(sed -n '/ACCENT_NAMES\[.*{/,/};/p' src/system/device/bootlogo.c | grep -o '"[a-z]*"' | tr -d '"')
colours=$(sed -n '/ACCENT_COLORS\[.*{/,/};/p' src/gui/shell/theme.c | sed -n 's|.*// \([a-z]*\) (#.*|\1|p')
count=$(sed -n 's/^#define THEME_ACCENT_COUNT //p' src/gui/shell/theme.h)
[ "$names" = "$colours" ] || { echo "WRONG: theme.c and bootlogo.c name different colours"; failed=1; }

# every accent, as this version and the older ones write it (those stop at 5)
i=0
for name in $names; do
	digit=$(printf %x $i)
	check "theme:2,a$digit,c0" "$name" 0
	check "theme:2,a$digit,c1" "$name" 1
	check "theme:1,a$digit,c1" "$name" 1
	[ -s "../sonix-packer/assets/R1/etc/boot-logo/dark-theme-$name.jpeg" ] ||
		{ echo "WRONG: no logo for $name (tools/gen-bootlogo.sh draws them)"; failed=1; }
	i=$((i + 1))
done
[ $i = 16 ] && [ "$count" = 16 ] || { echo "WRONG: $i names for $count accents, not 16"; failed=1; }

# the stock firmware's, an erased page, and junk
for junk in "" "theme:1" "theme:2" "$(printf 'theme:2\377\377\377\377\377\377')" "$(printf '\377\377\377')" \
	"theme:2,ag,c1" "theme:2,aA,c1" "theme:2,a-,c1" "theme:2,a10,c1" "theme:2,a3,c2" "theme:3,a3,c1"; do
	check "$junk" blue 0
done

[ $failed = 0 ] && echo "PASS: boot logo marker, $i accents"
exit $failed
