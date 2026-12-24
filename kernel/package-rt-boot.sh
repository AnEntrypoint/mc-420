#!/bin/sh
set -eu
USAGE="usage: package-rt-boot.sh <bcm2711 kernel dir> <alpine rpi tarball> <boot set out dir> <bcm2712 kernel dir>"
KDIR="${1:?$USAGE}"
TARBALL="${2:?$USAGE}"
OUT="${3:?$USAGE}"
KDIR_2712="${4:?$USAGE}"
ALPINE_RPI_TARBALL_SHA256=077ac4604f8a5fc1be6bd3fbc8b0ca8afcec1c79c0a1e528e001677392c2745b
INITFS_FEATURES="base kms mmc network squashfs usb"
HERE=$(cd "$(dirname "$0")" && pwd)
fail() { echo "[rt-boot] $*" >&2; exit 1; }

TARBALL_SHA256=$(sha256sum "$TARBALL" | cut -d' ' -f1)
[ "$TARBALL_SHA256" = "$ALPINE_RPI_TARBALL_SHA256" ] || fail "$TARBALL has sha256 $TARBALL_SHA256, not the pinned Alpine 3.20.3 rpi tarball $ALPINE_RPI_TARBALL_SHA256"
KVER=$(cat "$KDIR/kernel.release")
KVER_2712=$(cat "$KDIR_2712/kernel.release")
[ "$KVER" != "$KVER_2712" ] || fail "both kernels report $KVER: the bcm2712 build needs its own localversion"
[ "$(cat "$KDIR/kernel.commit")" = "$(cat "$KDIR_2712/kernel.commit")" ] || fail "the bcm2711 and bcm2712 kernels come from different commits"
WORK=$(mktemp -d)

mkdir -p "$WORK/alpine"
tar -xzf "$TARBALL" -C "$WORK/alpine" ./boot/modloop-rpi
unsquashfs -q -d "$WORK/oldmodloop" "$WORK/alpine/boot/modloop-rpi" modules/firmware

install_module_tree() {
  rm -rf "/lib/modules/$1"
  mkdir -p /lib/modules
  cp -a "$2/root/lib/modules/$1" "/lib/modules/$1"
  depmod "$1"
}

pack_modloop() {
  rm -rf "$WORK/modloop"
  mkdir -p "$WORK/modloop/modules"
  cp -a "/lib/modules/$1" "$WORK/modloop/modules/$1"
  sh "$HERE/select-firmware.sh" "/lib/modules/$1" "$WORK/oldmodloop/modules/firmware" "$WORK/modloop/modules/firmware"
  mksquashfs "$WORK/modloop" "$2" -comp xz -all-root -noappend -quiet
}

rm -rf "$OUT"
mkdir -p "$OUT/boot" "$OUT/overlays"
install_module_tree "$KVER" "$KDIR"
install_module_tree "$KVER_2712" "$KDIR_2712"
mkinitfs -F "$INITFS_FEATURES" -o "$OUT/boot/initramfs-rpi" "$KVER"
mkinitfs -F "$INITFS_FEATURES" -o "$OUT/boot/initramfs-rpi-2712" "$KVER_2712"
pack_modloop "$KVER" "$OUT/boot/modloop-rpi"
pack_modloop "$KVER_2712" "$OUT/boot/modloop-rpi-2712"

cp "$KDIR/Image" "$OUT/boot/vmlinuz-rpi"
cp "$KDIR_2712/Image" "$OUT/kernel_2712.img"
cp "$KDIR/config-$KVER" "$KDIR_2712/config-$KVER_2712" "$OUT/boot/"
cp "$KDIR"/*.dtb "$OUT/"
cp -a "$KDIR/overlays/." "$OUT/overlays/"
echo "$KVER" > "$OUT/boot/aloop-rt-kernel.release"
echo "$KVER_2712" > "$OUT/boot/aloop-rt-kernel-2712.release"
cp "$KDIR/kernel.commit" "$OUT/boot/aloop-rt-kernel.commit"

verify_kernel() {
  kver="$1"; image="$2"; initramfs="$3"; modloop="$4"; coverage="$5"
  unsquashfs -l "$modloop" > "$WORK/modloop.list"
  grep -q "modules/$kver/kernel" "$WORK/modloop.list" || fail "$(basename "$modloop") has no modules for $kver"
  zcat "$initramfs" | cpio -t 2>/dev/null | grep -q "lib/modules/$kver/" || fail "$(basename "$initramfs") has no modules for $kver"
  grep -aqF "$kver" "$image" || fail "$(basename "$image") does not report $kver"
  while read -r kind item; do
    case "$kind" in
      module) grep -qF "modules/$kver/$item" "$WORK/modloop.list" || fail "$(basename "$modloop") lacks $item, a sound driver the image may load" ;;
      overlay) [ -f "$OUT/overlays/$item.dtbo" ] || fail "overlays/$item.dtbo, a sound card overlay the image may load, is missing" ;;
    esac
  done < "$coverage"
  echo "[rt-boot] $kver: $(grep -c '^module ' "$coverage") sound modules in $(basename "$modloop"), $(grep -c '^overlay ' "$coverage") overlays"
}
verify_kernel "$KVER" "$OUT/boot/vmlinuz-rpi" "$OUT/boot/initramfs-rpi" "$OUT/boot/modloop-rpi" "$KDIR/audio-coverage"
verify_kernel "$KVER_2712" "$OUT/kernel_2712.img" "$OUT/boot/initramfs-rpi-2712" "$OUT/boot/modloop-rpi-2712" "$KDIR_2712/audio-coverage"
echo "[rt-boot] boot set for $KVER and $KVER_2712: $(du -sh "$OUT" | cut -f1)"
rm -rf "$WORK"
