#!/bin/sh
# Orange Pi Prime kernel: mainline stable source with the Armbian base config, merged with
# kernel/opi-reliability.fragment and, for OPI_VARIANT=rt, kernel/opi-rt.fragment.
# usage: build-rt-kernel-opi.sh <absolute out dir> <armbian base config file>
set -eu
OUT="${1:?usage: build-rt-kernel-opi.sh <out dir> <armbian config>}"
BASE_CONFIG="${2:?usage: build-rt-kernel-opi.sh <out dir> <armbian config>}"
VARIANT="${OPI_VARIANT:-base}"
KVER_BASE="${OPI_KERNEL_VERSION:-6.18.64}"
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
case "$VARIANT" in
  rt)   FRAGMENTS="$ROOT/kernel/opi-rt.fragment $ROOT/kernel/opi-reliability.fragment $ROOT/kernel/opi-lean.fragment" ;;
  base) FRAGMENTS="$ROOT/kernel/opi-reliability.fragment $ROOT/kernel/opi-lean.fragment" ;;
  *) echo "[opi-kernel] OPI_VARIANT must be rt or base, not $VARIANT" >&2; exit 1 ;;
esac
MAKE_ARGS="ARCH=arm64"
if [ "$(uname -m)" != "aarch64" ]; then MAKE_ARGS="$MAKE_ARGS CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}"; fi
DTB=allwinner/sun50i-h5-orangepi-prime.dtb

SRC="${OPI_KERNEL_SRC:-$PWD/linux-$KVER_BASE}"
if [ ! -f "$SRC/Makefile" ]; then
  curl -fsSL -o "$PWD/linux-$KVER_BASE.tar.xz" "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$KVER_BASE.tar.xz"
  tar -xJf "$PWD/linux-$KVER_BASE.tar.xz" -C "$PWD"
fi
cd "$SRC"
echo "[opi-kernel] variant $VARIANT: $(make -s kernelversion) from linux-$KVER_BASE"

for p in "$ROOT"/kernel/patches/*.patch; do
  [ -f "$p" ] || continue
  if patch -p1 -R -s --dry-run -f < "$p" >/dev/null 2>&1; then
    echo "[opi-kernel] already applied: $(basename "$p")"
  else
    patch -p1 -s < "$p" || { echo "[opi-kernel] $(basename "$p") does not apply" >&2; exit 1; }
    echo "[opi-kernel] applied $(basename "$p")"
  fi
done

cp "$BASE_CONFIG" .config
make $MAKE_ARGS olddefconfig >/dev/null
grep -E '^CONFIG_[A-Z0-9_]+=(y|m)$' .config | sort > "$PWD/base-enabled.txt"

./scripts/kconfig/merge_config.sh -m .config $FRAGMENTS >/dev/null
make $MAKE_ARGS olddefconfig >/dev/null
if [ "$VARIANT" = base ]; then
  # the Armbian r8723bs.ko (Wi-Fi) is built against this version string, so its vermagic matches
  ./scripts/config --file .config --set-str LOCALVERSION "-current-sunxi64"
  make $MAKE_ARGS olddefconfig >/dev/null
fi
for opt in CONFIG_SQUASHFS CONFIG_BLK_DEV_LOOP CONFIG_SND_USB_AUDIO CONFIG_SOFTLOCKUP_DETECTOR CONFIG_PSTORE_RAM CONFIG_SUNXI_WATCHDOG CONFIG_RTL8723BS; do
  grep -q "^$opt=[ym]$" .config || { echo "[opi-kernel] $opt did not survive olddefconfig" >&2; exit 1; }
done
if [ "$VARIANT" = rt ]; then
  for opt in CONFIG_PREEMPT_RT CONFIG_HZ_100; do
    grep -q "^$opt=[ym]$" .config || { echo "[opi-kernel] $opt did not survive olddefconfig" >&2; exit 1; }
  done
fi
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
if [ "$VARIANT" = base ] && [ -n "${OPI_EXTRA_MODULE:-}" ]; then
  # Wi-Fi: the source build of CONFIG_RTL8723BS is the same driver; the Armbian build is the verified base module, so it replaces it after a vermagic check
  KO_DIR="$OUT/root/lib/modules/$KVER/kernel/drivers/staging/rtl8723bs"
  install -D -m 644 "$OPI_EXTRA_MODULE" "$KO_DIR/r8723bs.ko"
  VM=$(modinfo -F vermagic "$KO_DIR/r8723bs.ko" | cut -d' ' -f1)
  [ "$VM" = "$KVER" ] || { echo "[opi-kernel] r8723bs vermagic $VM does not match $KVER" >&2; exit 1; }
  depmod -b "$OUT/root" "$KVER"
  echo "[opi-kernel] added the Armbian r8723bs module (vermagic $VM) to the $KVER tree"
fi
cp arch/arm64/boot/Image "$OUT/Image"
cp "arch/arm64/boot/dts/$DTB" "$OUT/sun50i-h5-orangepi-prime.dtb"
cp .config "$OUT/config-$KVER"
cp "$PWD/dropped-symbols.txt" "$OUT/dropped-symbols.txt"
echo "$KVER" > "$OUT/kernel.release"
echo "$VARIANT" > "$OUT/variant"
grep -q '^CONFIG_SOFTLOCKUP_DETECTOR=y' "$OUT/config-$KVER"
[ "$VARIANT" != rt ] || grep -q '^CONFIG_PREEMPT_RT=y' "$OUT/config-$KVER"
echo "[opi-kernel] built $KVER ($VARIANT): Image $(wc -c < "$OUT/Image") bytes, $(find "$OUT/root" -name '*.ko*' | wc -l) modules"
