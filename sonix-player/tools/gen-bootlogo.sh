#!/bin/sh
# Draws the boot logos, one per accent colour: a square turned about its corner,
# and the name. The colours and their names come from theme.c, so a new accent
# only needs this run again. Needs ImageMagick; from the repository's root:
#
#   sh sonix-player/tools/gen-bootlogo.sh [folder to write to]
set -eu
cd "$(dirname "$0")/.."
assets=../sonix-packer/assets/R1
font=$assets/usr/resource/sonix/fonts/selawik-light.ttf
out=${1:-$assets/etc/boot-logo}

# Drawn four times as large and scaled down, for smooth edges. The square is 168
# wide and turned 16 degrees about its lower left corner (180, 430); it then
# leans 46 to the left, so the pair is centred with that corner 23 further right.
sed -n '/ACCENT_COLORS\[.*{/,/^};/s|.*LV_COLOR_MAKE(\(.*\)),.*// \([a-z]*\) (#.*|\2 \1|p' src/gui/shell/theme.c |
	while read -r name rgb; do
		# baseline, which is all cmd_jpeg_display reads
		convert -size 1920x3200 xc:black \
			-fill none -stroke white -strokewidth 12 -draw "rectangle 722,1054 1382,1714" \
			-stroke none -fill "rgb($rgb)" -draw "translate 716,1720 rotate -16 rectangle 0,-672 672,0" \
			-font "$font" -pointsize 240 -fill white -annotate +421+2100 sonix \
			-fill "rgb($rgb)" -annotate +993+2100 pivot \
			-resize 25% -strip -interlace none -sampling-factor 4:4:4 -quality 92 "$out/dark-theme-$name.jpeg"
		echo "$name"
	done
