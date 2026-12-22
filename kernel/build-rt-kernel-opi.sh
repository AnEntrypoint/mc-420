#!/bin/sh
set -eu
USAGE="usage: build-rt-kernel-opi.sh <absolute out dir> <armbian base config file>"
OUT="${1:?$USAGE}"
BASE_CONFIG="${2:?$USAGE}"
VARIANT="${OPI_VARIANT:-base}"
HERE=$(cd "$(dirname "$0")" && pwd)
fail() { echo "[opi-kernel] $*" >&2; exit 1; }
. "$HERE/opi.pin"
ARMBIAN_WIFI_MODULE="${OPI_EXTRA_MODULE:-}"
ARMBIAN_WIFI_MODULE_LOCALVERSION="-current-sunxi64"
case "$VARIANT" in
  rt)   FRAGMENTS="$HERE/opi-rt.fragment $HERE/opi-reliability.fragment $HERE/opi-lean.fragment" ;;
  base) FRAGMENTS="$HERE/opi-reliability.fragment $HERE/opi-lean.fragment" ;;
  *) fail "OPI_VARIANT must be rt or base, not $VARIANT" ;;
esac
MAKE_ARGS="ARCH=arm64"
if [ "$(uname -m)" != "aarch64" ]; then MAKE_ARGS="$MAKE_ARGS CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}"; fi
DTB=allwinner/sun50i-h5-orangepi-prime.dtb
TARBALL="linux-$OPI_KERNEL_VERSION.tar.xz"

SRC="${OPI_KERNEL_SRC:-$PWD/linux-$OPI_KERNEL_VERSION}"
if [ ! -f "$SRC/Makefile" ]; then
  curl -fsSL -o "$PWD/$TARBALL" "https://cdn.kernel.org/pub/linux/kernel/v6.x/$TARBALL"
  TARBALL_SHA256=$(sha256sum "$PWD/$TARBALL" | cut -d' ' -f1)
  [ "$TARBALL_SHA256" = "$OPI_KERNEL_SHA256" ] || fail "$TARBALL has sha256 $TARBALL_SHA256, kernel/opi.pin pins $OPI_KERNEL_SHA256"
  tar -xJf "$PWD/$TARBALL" -C "$PWD"
fi
cd "$SRC"
SOURCE_VERSION=$(make -s kernelversion)
[ "$SOURCE_VERSION" = "$OPI_KERNEL_VERSION" ] || fail "$SRC is $SOURCE_VERSION, kernel/opi.pin pins $OPI_KERNEL_VERSION"
echo "[opi-kernel] variant $VARIANT: $SOURCE_VERSION from $TARBALL (sha256 $OPI_KERNEL_SHA256), base config from $OPI_ARMBIAN_IMAGE"

for p in "$HERE"/patches/opi/*.patch; do
  [ -f "$p" ] || continue
  if patch -p1 -R -s --dry-run -f < "$p" >/dev/null 2>&1; then
    echo "[opi-kernel] already applied: $(basename "$p")"
  else
    patch -p1 -s < "$p" || fail "$(basename "$p") does not apply"
    echo "[opi-kernel] applied $(basename "$p")"
  fi
done

KBUILD_BUILD_VERSION="${RT_BOOT_BUILD_ID:-opi-$OPI_KERNEL_VERSION}"
KBUILD_BUILD_TIMESTAMP=$(date -u +%F)
KBUILD_BUILD_USER=aloop
KBUILD_BUILD_HOST=rt-boot
export KBUILD_BUILD_VERSION KBUILD_BUILD_TIMESTAMP KBUILD_BUILD_USER KBUILD_BUILD_HOST

cp "$BASE_CONFIG" .config
make $MAKE_ARGS olddefconfig >/dev/null
grep -E '^CONFIG_[A-Z0-9_]+=(y|m)$' .config | sort > "$PWD/base-enabled.txt"

./scripts/kconfig/merge_config.sh -m .config $FRAGMENTS >/dev/null
make $MAKE_ARGS olddefconfig >/dev/null
if [ "$VARIANT" = base ]; then
  ./scripts/config --file .config --set-str LOCALVERSION "$ARMBIAN_WIFI_MODULE_LOCALVERSION"
  make $MAKE_ARGS olddefconfig >/dev/null
fi
for opt in CONFIG_SQUASHFS CONFIG_BLK_DEV_LOOP CONFIG_SND_USB_AUDIO CONFIG_SOFTLOCKUP_DETECTOR CONFIG_PSTORE_RAM CONFIG_SUNXI_WATCHDOG CONFIG_RTL8723BS CONFIG_NF_TABLES; do
  grep -q "^$opt=[ym]$" .config || fail "$opt did not survive olddefconfig"
done
grep -q '^CONFIG_NF_TABLES_INET=y$' .config || fail "CONFIG_NF_TABLES_INET did not survive olddefconfig"
if [ "$VARIANT" = rt ]; then
  for opt in CONFIG_PREEMPT_RT CONFIG_HZ_100; do
    grep -q "^$opt=[ym]$" .config || fail "$opt did not survive olddefconfig"
  done
  for opt in CONFIG_SQUASHFS_ZSTD CONFIG_OVERLAY_FS; do
    grep -q "^$opt=y$" .config || fail "$opt, which mounts the prebuilt root from the initramfs, is not built in"
  done
fi
"$HERE/build-rt-kernel.sh" --audio-requirements opi > "$PWD/opi-audio-requirements.txt"
while read -r kind item; do
  [ "$kind" = kconfig ] || continue
  grep -Eq "^CONFIG_$item=(y|m)$" .config || fail "CONFIG_$item, named by the audio setups for the Orange Pi, is not =m or =y: add it to kernel/opi-lean.fragment"
done < "$PWD/opi-audio-requirements.txt"
grep -E '^CONFIG_HARDLOCKUP_DETECTOR[A-Z_]*=' .config | tr '\n' ' ' | sed 's/^/[opi-kernel] lockup: /'; echo
grep -E '^CONFIG_[A-Z0-9_]+=(y|m)$' .config | sort > "$PWD/variant-enabled.txt"
comm -23 "$PWD/base-enabled.txt" "$PWD/variant-enabled.txt" > "$PWD/dropped-symbols.txt" || true
echo "[opi-kernel] Armbian options that did not survive the $VARIANT config: $(wc -l < "$PWD/dropped-symbols.txt")"

make $MAKE_ARGS -j"$(nproc)" Image modules "$DTB"
KVER=$(make -s $MAKE_ARGS kernelrelease)

rm -rf "$OUT"
mkdir -p "$OUT/root"
make $MAKE_ARGS INSTALL_MOD_PATH="$OUT/root" INSTALL_MOD_STRIP=1 modules_install
rm -f "$OUT/root/lib/modules/$KVER/build" "$OUT/root/lib/modules/$KVER/source"
if [ "$VARIANT" = base ] && [ -n "$ARMBIAN_WIFI_MODULE" ]; then
  WIFI_MODULE_DIR="$OUT/root/lib/modules/$KVER/kernel/drivers/staging/rtl8723bs"
  install -D -m 644 "$ARMBIAN_WIFI_MODULE" "$WIFI_MODULE_DIR/r8723bs.ko"
  VM=$(modinfo -F vermagic "$WIFI_MODULE_DIR/r8723bs.ko" | cut -d' ' -f1)
  [ "$VM" = "$KVER" ] || fail "r8723bs vermagic $VM does not match $KVER"
  depmod -b "$OUT/root" "$KVER"
  echo "[opi-kernel] added the Armbian r8723bs module (vermagic $VM) to the $KVER tree"
fi
cp arch/arm64/boot/Image "$OUT/Image"
cp "arch/arm64/boot/dts/$DTB" "$OUT/sun50i-h5-orangepi-prime.dtb"
cp .config "$OUT/config-$KVER"
cp "$PWD/dropped-symbols.txt" "$OUT/dropped-symbols.txt"
cp "$BASE_CONFIG" "$OUT/armbian-base.config"
echo "$KVER" > "$OUT/kernel.release"
echo "$VARIANT" > "$OUT/variant"
echo "$TARBALL sha256:$OPI_KERNEL_SHA256 config:$OPI_ARMBIAN_IMAGE" > "$OUT/kernel.commit"
grep -q '^CONFIG_SOFTLOCKUP_DETECTOR=y' "$OUT/config-$KVER"
[ "$VARIANT" != rt ] || grep -q '^CONFIG_PREEMPT_RT=y' "$OUT/config-$KVER"
echo "[opi-kernel] built $KVER ($VARIANT, uname -v #$KBUILD_BUILD_VERSION): Image $(wc -c < "$OUT/Image") bytes, $(find "$OUT/root" -name '*.ko*' | wc -l) modules"
