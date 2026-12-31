#!/bin/bash
# Rebuilds a Sonix .upt that is known to work on the player, swapping in only
# this tree's sonix_player, sonix_launch, usr/resource/sonix and the boot logo
# (its pictures and the start script that shows one), and leaving out the stock
# files nothing uses (STOCK_UNUSED in sonix_firmware_packer.sh). The kernel, the
# other start scripts and everything else of the stock base stay byte for byte as
# they were, so a flash that fails can only be down to those.
#
#   ./sonix_repack.sh visualiser_r1.upt R1 r1.upt
#
# Needs sonix_player and sonix_launch next to it, like the packer, and the
# packer's tools (7z, squashfs-tools, genisoimage, python3). Run it on Linux or
# in the Docker image (sonix-player/tools/Dockerfile).
set -euo pipefail

SRC=${1:?usage: $0 known-good.upt R1 out.upt}
MODEL=${2:?model folder under assets/, always R1}
OUT=${3:?output .upt}
ROOTFS_MAX=$((0x2d00000))

# An image has one model's kernel and drivers in it, and nothing on the player
# checks that before it is flashed.
[ "$MODEL" = R1 ] || { echo "this firmware is for the HiBy R1 only, not for $MODEL" >&2; exit 1; }

cd "$(dirname "$0")"
for bin in sonix_player sonix_launch; do
	head=$(od -An -tx1 -N20 "$bin" | tr -d ' \n')
	[ "${head:0:12}" = 7f454c460101 ] && [ "${head:32:8}" = 02000800 ] ||
		{ echo "$bin is not built for the player (make target in sonix-player)" >&2; exit 1; }
done
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
OTA=$W/upt/ota_v0

7z x "$SRC" -o"$W/upt" -y > /dev/null
# HiBy's v2.0 firmware brought a new bootloader that Sonix's kernel predates:
# an image built on it left an R1 looping in the updater (see README).
if [ -e "$OTA/ota_compatibility.in" ]; then
	echo "$SRC is built on HiBy v2.0 stock firmware: refusing (see README)" >&2
	exit 1
fi

cat "$OTA"/rootfs.squashfs.* > "$W/old.squashfs"
want=$(awk '/^img_name=/ { r = /rootfs/ } r && sub(/^img_md5=/, "")' "$OTA/ota_update.in" | tr -d '\r ')
[ "$(md5sum "$W/old.squashfs" | cut -c1-32)" = "$want" ] || { echo "$SRC is damaged: its rootfs does not match its md5" >&2; exit 1; }
unsquashfs -q -d "$W/root" "$W/old.squashfs" > /dev/null
[ -x "$W/root/usr/bin/sonix_player" ] || { echo "$SRC is not a Sonix image" >&2; exit 1; }
[ -f "$W/root/module_driver/x1600_hiby_r1_sound_card.sh" ] || { echo "$SRC is not for a HiBy R1: refusing" >&2; exit 1; }
# Everything below writes or deletes through these paths: a symlink in an image would
# send it outside the work folder.
for p in etc etc/init.d etc/init.d/S11jpeg_display_shell etc/init.d/S50sys_server etc/boot-logo usr usr/bin usr/lib usr/share usr/resource usr/resource/sonix usr/bin/sonix_player usr/bin/sonix_launch; do
	[ ! -L "$W/root/$p" ] || { echo "$SRC has a symlink at $p: refusing" >&2; exit 1; }
done

install -m 777 sonix_player "$W/root/usr/bin/sonix_player"
install -m 755 sonix_launch "$W/root/usr/bin/sonix_launch"
rm -rf "$W/root/usr/resource/sonix"
cp -r "assets/$MODEL/usr/resource/sonix" "$W/root/usr/resource/sonix"
# The logo's start script may mount the user data early, and S21mount_ubifs has to
# wait for that: two mounts at once can erase the partition.
grep -qs /tmp/.userdata_mounting "$W/root/etc/init.d/S21mount_ubifs" ||
	{ echo "$SRC mounts the user data without waiting for the boot logo: refusing" >&2; exit 1; }
rm -rf "$W/root/etc/boot-logo"
cp -r "assets/$MODEL/etc/boot-logo" "$W/root/etc/boot-logo"
chmod -R a+rX "$W/root/usr/resource/sonix" "$W/root/etc/boot-logo"
install -m 755 "assets/$MODEL/etc/init.d/S11jpeg_display_shell" "$W/root/etc/init.d/S11jpeg_display_shell"

# The stock script empties /mnt before the card's daemon starts, card or no card.
# Written back into the same file, which keeps its mode.
sys_server="$W/root/etc/init.d/S50sys_server"
if [ -f "$sys_server" ]; then
	grep -vE '^[[:space:]]*rm -rf /mnt/\*[[:space:]]*$' "$sys_server" > "$W/S50sys_server"
	cat "$W/S50sys_server" > "$sys_server"
	sh -n "$sys_server"
fi

# The packer's own list, read from it so that there is one. A path the assets
# bring is ours, not the stock player's, and stays.
eval "$(sed -n '/^STOCK_UNUSED=(/,/^)/p' sonix_firmware_packer.sh)"
[ "${#STOCK_UNUSED[@]}" -gt 0 ] || { echo "no STOCK_UNUSED in sonix_firmware_packer.sh" >&2; exit 1; }
for pattern in "${STOCK_UNUSED[@]}"; do
	for path in "$W/root"/$pattern; do # unquoted: the pattern expands here
		[ -e "$path" ] || [ -L "$path" ] || continue
		rel=${path#"$W/root/"}
		if [ -e "assets/$MODEL/$rel" ] || [ -L "assets/$MODEL/$rel" ]; then continue; fi
		rm -rf "$path"
		echo "left out: $rel"
	done
done

find "$W/root" \( -name '.DS_Store' -o -name '._*' \) -type f -delete

# The Sonix images name the accented language files decomposed (NFD, as macOS
# stores them); a copy through Docker's file sharing arrives composed (NFC).
python3 - "$W/root/usr/resource/sonix" <<'EOF'
import os, sys, unicodedata
for root, dirs, files in os.walk(sys.argv[1], topdown=False):
    for n in files + dirs:
        m = unicodedata.normalize('NFD', n)
        if m != n:
            os.rename(os.path.join(root, n), os.path.join(root, m))
EOF

stamp=$(date +%d%m%Y%H%M)
sed -i "s/\"build_version\": *\"[^\"]*\"/\"build_version\": \"$stamp\"/" \
	"$W/root/usr/resource/sonix/components/system-info.json"

mksquashfs "$W/root" "$W/rootfs.squashfs" -comp lzo -all-root > /dev/null
size=$(stat -c %s "$W/rootfs.squashfs")
[ "$size" -le "$ROOTFS_MAX" ] || { echo "rootfs is $size bytes, over $ROOTFS_MAX" >&2; exit 1; }
whole=$(md5sum "$W/rootfs.squashfs" | cut -c1-32)

# The chunk chain, as write_chunks in sonix_firmware_packer.sh: 512 KiB chunks
# named NAME.NNNN.<md5 of the previous chunk>, the first after the whole image.
rm -f "$OTA"/rootfs.squashfs.* "$OTA"/ota_md5_rootfs.squashfs.*
split -b 524288 -a 4 "$W/rootfs.squashfs" "$W/chunk_"
md5_file="$OTA/ota_md5_rootfs.squashfs.$whole"
: > "$md5_file"
count=0
prev=$whole
for f in "$W"/chunk_*; do
	chunk="$OTA/rootfs.squashfs.$(printf %04d $count).$prev"
	mv "$f" "$chunk"
	prev=$(md5sum "$chunk" | cut -c1-32)
	echo "$prev" >> "$md5_file"
	count=$((count + 1))
done

# Only the rootfs entry of ota_update.in changes; the kernel's stays.
awk -v size="$size" -v md5="$whole" '
	/^img_name=/ { rootfs = ($0 == "img_name=rootfs.squashfs") }
	rootfs && /^img_size=/ { $0 = "img_size=" size }
	rootfs && /^img_md5=/ { $0 = "img_md5=" md5 }
	{ print }' "$OTA/ota_update.in" > "$W/ota_update.in"
mv "$W/ota_update.in" "$OTA/ota_update.in"

rm -f "$OUT"
genisoimage -o "$OUT" -J -r "$W/upt" > /dev/null 2>&1 || { rm -f "$OUT"; echo "$OUT was not written" >&2; exit 1; }
echo "$OUT: rootfs $size bytes (max $ROOTFS_MAX), $count chunks, md5 $whole, build_version $stamp"
