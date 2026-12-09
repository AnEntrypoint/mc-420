#!/bin/sh
# PREEMPT_RT kernel for the Orange Pi Prime (Allwinner H5): mainline stable source
# with the Armbian base config, merged with kernel/opi-rt.fragment.
# usage: build-rt-kernel-opi.sh <absolute out dir> <armbian base config file>
set -eu
OUT="${1:?usage: build-rt-kernel-opi.sh <out dir> <armbian config>}"
BASE_CONFIG="${2:?usage: build-rt-kernel-opi.sh <out dir> <armbian config>}"
KVER_BASE="${OPI_KERNEL_VERSION:-6.18.64}"
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
MAKE_ARGS="ARCH=arm64"
if [ "$(uname -m)" != "aarch64" ]; then MAKE_ARGS="$MAKE_ARGS CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}"; fi
DTB=allwinner/sun50i-h5-orangepi-prime.dtb

SRC="${OPI_KERNEL_SRC:-$PWD/linux-$KVER_BASE}"
if [ ! -f "$SRC/Makefile" ]; then
  curl -fsSL -o "$PWD/linux-$KVER_BASE.tar.xz" "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$KVER_BASE.tar.xz"
  tar -xJf "$PWD/linux-$KVER_BASE.tar.xz" -C "$PWD"
fi
cd "$SRC"
echo "[rt-kernel] source $(make -s kernelversion) from linux-$KVER_BASE"

cp "$BASE_CONFIG" .config
make $MAKE_ARGS olddefconfig >/dev/null
grep -E '^CONFIG_[A-Z0-9_]+=(y|m)$' .config | sort > "$PWD/base-enabled.txt"

./scripts/kconfig/merge_config.sh -m .config "$ROOT/kernel/opi-rt.fragment" >/dev/null
make $MAKE_ARGS olddefconfig >/dev/null
for opt in CONFIG_PREEMPT_RT CONFIG_HZ_1000 CONFIG_SQUASHFS CONFIG_BLK_DEV_LOOP CONFIG_SND_USB_AUDIO; do
  grep -q "^$opt=[ym]$" .config || { echo "[rt-kernel] $opt did not survive olddefconfig" >&2; exit 1; }
done
grep -E '^CONFIG_[A-Z0-9_]+=(y|m)$' .config | sort > "$PWD/rt-enabled.txt"
comm -23 "$PWD/base-enabled.txt" "$PWD/rt-enabled.txt" > "$PWD/dropped-symbols.txt" || true
echo "[rt-kernel] Armbian options that did not survive the RT config: $(wc -l < "$PWD/dropped-symbols.txt")"

make $MAKE_ARGS -j"$(nproc)" Image modules "arch/arm64/boot/dts/$DTB"
KVER=$(make -s $MAKE_ARGS kernelrelease)

rm -rf "$OUT"
mkdir -p "$OUT/root"
make $MAKE_ARGS INSTALL_MOD_PATH="$OUT/root" INSTALL_MOD_STRIP=1 modules_install
rm -f "$OUT/root/lib/modules/$KVER/build" "$OUT/root/lib/modules/$KVER/source"
cp arch/arm64/boot/Image "$OUT/Image"
cp "arch/arm64/boot/dts/$DTB" "$OUT/sun50i-h5-orangepi-prime.dtb"
cp .config "$OUT/config-$KVER"
cp "$PWD/dropped-symbols.txt" "$OUT/dropped-symbols.txt"
echo "$KVER" > "$OUT/kernel.release"
grep -q '^CONFIG_PREEMPT_RT=y' "$OUT/config-$KVER"
echo "[rt-kernel] built $KVER: Image $(wc -c < "$OUT/Image") bytes, $(find "$OUT/root" -name '*.ko*' | wc -l) modules"
