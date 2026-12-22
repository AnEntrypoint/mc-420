#!/bin/sh
set -eu
OUT="${1:?usage: build-rt-kernel.sh <out dir>}"
BRANCH="${RPI_KERNEL_BRANCH:-rpi-6.12.y}"
SRC="${RPI_KERNEL_SRC:-$PWD/linux-rpi}"
HERE=$(cd "$(dirname "$0")" && pwd)
MAKE_ARGS="ARCH=arm64"
if [ "$(uname -m)" != "aarch64" ]; then MAKE_ARGS="$MAKE_ARGS CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}"; fi

if [ ! -d "$SRC/.git" ]; then
  git clone --depth 1 --branch "$BRANCH" https://github.com/raspberrypi/linux.git "$SRC"
fi
echo "[rt-kernel] source $(git -C "$SRC" rev-parse HEAD) ($BRANCH)"

cd "$SRC"
IRQCHIP_SRC=drivers/irqchip/irq-bcm2836.c
if ! grep -q 'housekeeping_cpu(irq_route' "$IRQCHIP_SRC"; then
  sed -i -e 's|^#include <linux/cpu.h>$|#include <linux/cpu.h>\n#include <linux/sched/isolation.h>|' \
    -e 's|if (cpu_active(irq_route)) {|if (cpu_active(irq_route) \&\& housekeeping_cpu(irq_route, HK_TYPE_DOMAIN)) {|' "$IRQCHIP_SRC"
fi
grep -q '^#include <linux/sched/isolation.h>$' "$IRQCHIP_SRC"
grep -q 'housekeeping_cpu(irq_route, HK_TYPE_DOMAIN)' "$IRQCHIP_SRC"
make $MAKE_ARGS bcm2711_defconfig
./scripts/kconfig/merge_config.sh -m .config "$HERE/rt.fragment"
make $MAKE_ARGS olddefconfig
for opt in CONFIG_PREEMPT_RT CONFIG_HZ_250 CONFIG_RCU_LAZY CONFIG_SQUASHFS CONFIG_BLK_DEV_LOOP; do
  grep -q "^$opt=y" .config || { echo "[rt-kernel] $opt did not survive olddefconfig" >&2; exit 1; }
done
make $MAKE_ARGS -j"$(nproc)" Image modules dtbs
KVER=$(make -s $MAKE_ARGS kernelrelease)

rm -rf "$OUT"
mkdir -p "$OUT/root" "$OUT/overlays"
make $MAKE_ARGS INSTALL_MOD_PATH="$OUT/root" INSTALL_MOD_STRIP=1 modules_install
rm -f "$OUT/root/lib/modules/$KVER/build" "$OUT/root/lib/modules/$KVER/source"
cp arch/arm64/boot/Image "$OUT/Image"
cp arch/arm64/boot/dts/broadcom/*.dtb "$OUT/"
cp arch/arm64/boot/dts/overlays/*.dtb* "$OUT/overlays/"
[ -f arch/arm64/boot/dts/overlays/README ] && cp arch/arm64/boot/dts/overlays/README "$OUT/overlays/"
cp .config "$OUT/config-$KVER"
echo "$KVER" > "$OUT/kernel.release"
git rev-parse HEAD > "$OUT/kernel.commit"
echo "[rt-kernel] built $KVER: $(ls "$OUT"/*.dtb | wc -l) dtbs, $(find "$OUT/root" -name '*.ko*' | wc -l) modules"
