#!/bin/sh
set -eu
KDIR="${1:?usage: package-rt-boot.sh <kernel out dir> <alpine rpi tarball> <boot set out dir>}"
TARBALL="${2:?}"
OUT="${3:?}"
KVER=$(cat "$KDIR/kernel.release")
WORK=$(mktemp -d)

mkdir -p "$WORK/alpine"
tar -xzf "$TARBALL" -C "$WORK/alpine" ./boot/modloop-rpi
unsquashfs -q -d "$WORK/oldmodloop" "$WORK/alpine/boot/modloop-rpi" modules/firmware

rm -rf "/lib/modules/$KVER"
mkdir -p /lib/modules
cp -a "$KDIR/root/lib/modules/$KVER" "/lib/modules/$KVER"
depmod "$KVER"

rm -rf "$OUT"
mkdir -p "$OUT/boot" "$OUT/overlays"
mkinitfs -F "base kms mmc network squashfs usb" -o "$OUT/boot/initramfs-rpi" "$KVER"

mkdir -p "$WORK/modloop/modules"
cp -a "/lib/modules/$KVER" "$WORK/modloop/modules/$KVER"
cp -a "$WORK/oldmodloop/modules/firmware" "$WORK/modloop/modules/firmware"
mksquashfs "$WORK/modloop" "$OUT/boot/modloop-rpi" -comp xz -all-root -noappend -quiet

cp "$KDIR/Image" "$OUT/boot/vmlinuz-rpi"
cp "$KDIR/config-$KVER" "$OUT/boot/"
cp "$KDIR"/*.dtb "$OUT/"
cp -a "$KDIR/overlays/." "$OUT/overlays/"
echo "$KVER" > "$OUT/boot/aloop-rt-kernel.release"

unsquashfs -l "$OUT/boot/modloop-rpi" | grep -q "modules/$KVER/kernel" || { echo "[rt-boot] modloop has no modules for $KVER" >&2; exit 1; }
zcat "$OUT/boot/initramfs-rpi" | cpio -t 2>/dev/null | grep -q "lib/modules/$KVER/" || { echo "[rt-boot] initramfs has no modules for $KVER" >&2; exit 1; }
grep -aq "$KVER" "$OUT/boot/vmlinuz-rpi" || { echo "[rt-boot] kernel image does not report $KVER" >&2; exit 1; }
echo "[rt-boot] boot set for $KVER: $(du -sh "$OUT" | cut -f1)"
rm -rf "$WORK"
