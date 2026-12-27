#!/bin/sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
AUDIO_SETUPS="$ROOT/config/audio-setups.conf"
USAGE="usage: build-rt-kernel.sh <out dir> | build-rt-kernel.sh --audio-requirements <pi|opi>"
fail() { echo "[rt-kernel] $*" >&2; exit 1; }

i2s_controller_rows() {
  echo "pi||SND_BCM2835_SOC_I2S SND_DESIGNWARE_I2S"
}

audio_rows_without_setups_table() {
  cat <<'ROWS'
pi|hifiberry-dac|SND_RPI_SIMPLE_SOUNDCARD SND_SOC_PCM5102A
pi|hifiberry-dacplus|SND_BCM2708_SOC_HIFIBERRY_DACPLUS SND_SOC_PCM512x_I2C
pi|hifiberry-dacplusadc|SND_BCM2708_SOC_HIFIBERRY_DACPLUSADC
pi|hifiberry-dacplusadcpro|SND_BCM2708_SOC_HIFIBERRY_DACPLUSADCPRO
pi|hifiberry-digi|SND_BCM2708_SOC_HIFIBERRY_DIGI
pi|hifiberry-amp|SND_BCM2708_SOC_HIFIBERRY_AMP
pi|iqaudio-dacplus|SND_BCM2708_SOC_IQAUDIO_DAC SND_SOC_PCM512x_I2C
pi|iqaudio-codec|SND_BCM2708_SOC_IQAUDIO_CODEC SND_SOC_DA7213
pi|justboom-dac|SND_BCM2708_SOC_JUSTBOOM_DAC
pi|wm8960-soundcard|SND_SOC_WM8960 SND_SIMPLE_CARD
pi|max98357a|SND_SOC_MAX98357A SND_SIMPLE_CARD
pi|pisound|SND_PISOUND
pi|audioinjector-wm8731-audio|SND_AUDIOINJECTOR_PI_SOUNDCARD SND_SOC_WM8731_I2C
pi|audioinjector-addons|SND_AUDIOINJECTOR_OCTO_SOUNDCARD
pi|audioinjector-isolated-soundcard|SND_AUDIOINJECTOR_ISOLATED_SOUNDCARD
pi|fe-pi-audio|SND_BCM2708_SOC_FE_PI_AUDIO SND_SOC_SGTL5000
ROWS
}

audio_rows() {
  i2s_controller_rows
  if [ -f "$AUDIO_SETUPS" ]; then
    awk -F'|' 'NR == 1 && $1 ~ /^[ \t]*name[ \t]*$/ { next } /^[ \t]*(#|$)/ { next } { print $2 "|" $3 "|" $12 }' "$AUDIO_SETUPS"
  else
    audio_rows_without_setups_table
  fi
}

audio_requirements() {
  case "$1" in
    pi|opi) ;;
    *) fail "board family must be pi or opi, not $1" ;;
  esac
  audio_rows | awk -F'|' -v family="$1" '
    function trim(s) { gsub(/^[ \t\r]+|[ \t\r]+$/, "", s); return s }
    function names_family(boards,   n, i, t, parts, named) {
      n = split(boards, parts, "[ ,;/+]+")
      named = 0
      for (i = 1; i <= n; i++) {
        t = tolower(parts[i])
        if (t == "") continue
        named = 1
        if (t == "all" || t == "any" || t == "*") return 1
        if (family == "pi" && t ~ /^(pi|rpi|raspberry|zero|cm[0-9])/) return 1
        if (family == "opi" && t ~ /^(opi|orange)/) return 1
      }
      return !named
    }
    {
      if (!names_family(trim($1))) next
      n = split(trim($2), parts, "[ \t;]+")
      for (i = 1; i <= n; i++) {
        t = parts[i]; sub(/^dtoverlay=/, "", t); sub(/,.*/, "", t)
        if (family == "pi" && t != "" && t != "-" && tolower(t) != "none") print "overlay " t
      }
      n = split(trim($3), parts, "[ \t,;+]+")
      for (i = 1; i <= n; i++) {
        t = parts[i]; sub(/^CONFIG_/, "", t); sub(/=.*/, "", t)
        if (t != "" && t != "-" && tolower(t) != "none") print "kconfig " t
      }
    }' | LC_ALL=C sort -u
}

if [ "${1:-}" = "--audio-requirements" ]; then
  audio_requirements "${2:?$USAGE}"
  exit 0
fi

OUT="${1:?$USAGE}"
FLAVOR="${RPI_KERNEL_FLAVOR:-2711}"
case "$FLAVOR" in
  2711) DEFCONFIG=bcm2711_defconfig; FLAVOR_LOCALVERSION="-aloop-rt"; BUILD_TARGETS="Image modules dtbs" ;;
  2712) DEFCONFIG=bcm2712_defconfig; FLAVOR_LOCALVERSION="-aloop-rt-2712"; BUILD_TARGETS="Image modules" ;;
  *) fail "RPI_KERNEL_FLAVOR must be 2711 or 2712, not $FLAVOR" ;;
esac
COMMIT=$(tr -d '[:space:]' < "$HERE/rpi.commit")
echo "$COMMIT" | grep -Eq '^[0-9a-f]{40}$' || fail "kernel/rpi.commit must hold one full raspberrypi/linux commit sha"
SRC="${RPI_KERNEL_SRC:-$PWD/linux-rpi}"
MAKE_ARGS="ARCH=arm64"
if [ "$(uname -m)" != "aarch64" ]; then MAKE_ARGS="$MAKE_ARGS CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}"; fi
LOCALVERSION=
export LOCALVERSION

if [ ! -d "$SRC/.git" ]; then
  git init -q "$SRC"
  git -C "$SRC" fetch -q --depth 1 https://github.com/raspberrypi/linux.git "$COMMIT"
  git -C "$SRC" checkout -q --detach FETCH_HEAD
fi
HEAD_COMMIT=$(git -C "$SRC" rev-parse HEAD)
[ "$HEAD_COMMIT" = "$COMMIT" ] || fail "$SRC is at $HEAD_COMMIT, kernel/rpi.commit pins $COMMIT"
echo "[rt-kernel] source $COMMIT (kernel/rpi.commit), flavor bcm$FLAVOR"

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

KBUILD_BUILD_VERSION="${RT_BOOT_BUILD_ID:-$(echo "$COMMIT" | cut -c1-12)}"
KBUILD_BUILD_TIMESTAMP=$(git log -1 --format=%cs HEAD)
KBUILD_BUILD_USER=aloop
KBUILD_BUILD_HOST=rt-boot
export KBUILD_BUILD_VERSION KBUILD_BUILD_TIMESTAMP KBUILD_BUILD_USER KBUILD_BUILD_HOST

make $MAKE_ARGS "$DEFCONFIG"
./scripts/kconfig/merge_config.sh -m .config "$HERE/rt.fragment" "$HERE/rpi-lean.fragment"
./scripts/config --file .config --set-str LOCALVERSION "$FLAVOR_LOCALVERSION"
make $MAKE_ARGS olddefconfig

require_built_in() {
  for opt in "$@"; do
    grep -q "^$opt=y$" .config || fail "$opt did not survive olddefconfig"
  done
}
require_built_in CONFIG_PREEMPT_RT CONFIG_HZ_1000 CONFIG_SQUASHFS CONFIG_BLK_DEV_LOOP CONFIG_SQUASHFS_ZSTD CONFIG_OVERLAY_FS \
  CONFIG_IPV6 CONFIG_I2C_CHARDEV CONFIG_NVMEM_RMEM CONFIG_FW_LOADER_COMPRESS_ZSTD \
  CONFIG_SOFTLOCKUP_DETECTOR CONFIG_BOOTPARAM_SOFTLOCKUP_PANIC \
  CONFIG_HARDLOCKUP_DETECTOR CONFIG_HARDLOCKUP_DETECTOR_BUDDY CONFIG_BOOTPARAM_HARDLOCKUP_PANIC \
  CONFIG_DETECT_HUNG_TASK CONFIG_BOOTPARAM_HUNG_TASK_PANIC CONFIG_PANIC_ON_OOPS
grep -q '^CONFIG_PANIC_TIMEOUT=10$' .config || fail "CONFIG_PANIC_TIMEOUT=10 did not survive olddefconfig"
grep -Eq '^CONFIG_NF_TABLES=(y|m)$' .config || fail "CONFIG_NF_TABLES, which the stage firewall needs, did not survive olddefconfig"
require_built_in CONFIG_NF_TABLES_INET
grep -qx "CONFIG_LOCALVERSION=\"$FLAVOR_LOCALVERSION\"" .config || fail "CONFIG_LOCALVERSION is not $FLAVOR_LOCALVERSION"
[ "$FLAVOR" != 2712 ] || require_built_in CONFIG_ARM64_16K_PAGES
echo "[rt-kernel] lockup detectors: $(grep -E '^CONFIG_(SOFT|HARD)LOCKUP_DETECTOR[A-Z_]*=y' .config | tr '\n' ' ')"

AUDIO_REQUIREMENTS=$(mktemp)
audio_requirements pi > "$AUDIO_REQUIREMENTS"
while read -r kind item; do
  [ "$kind" = kconfig ] || continue
  grep -Eq "^CONFIG_$item=(y|m)$" .config || fail "CONFIG_$item, named by the audio setups, is not =m or =y after olddefconfig: add it to kernel/rt.fragment"
done < "$AUDIO_REQUIREMENTS"

make $MAKE_ARGS -j"$(nproc)" $BUILD_TARGETS
KVER=$(make -s $MAKE_ARGS kernelrelease)
case "$KVER" in
  *"$FLAVOR_LOCALVERSION") ;;
  *) fail "kernelrelease $KVER does not end in $FLAVOR_LOCALVERSION" ;;
esac

rm -rf "$OUT"
mkdir -p "$OUT/root"
make $MAKE_ARGS INSTALL_MOD_PATH="$OUT/root" INSTALL_MOD_STRIP=1 modules_install
rm -f "$OUT/root/lib/modules/$KVER/build" "$OUT/root/lib/modules/$KVER/source"
MODULE_TREE="$OUT/root/lib/modules/$KVER"
cp arch/arm64/boot/Image "$OUT/Image"
if [ "$FLAVOR" = 2711 ]; then
  mkdir -p "$OUT/overlays"
  cp arch/arm64/boot/dts/broadcom/*.dtb "$OUT/"
  cp arch/arm64/boot/dts/overlays/*.dtb* "$OUT/overlays/"
  [ -f arch/arm64/boot/dts/overlays/README ] && cp arch/arm64/boot/dts/overlays/README "$OUT/overlays/"
fi
cp .config "$OUT/config-$KVER"
echo "$KVER" > "$OUT/kernel.release"
echo "$COMMIT" > "$OUT/kernel.commit"

installed_module_for() {
  for candidate in "$1" "$1.xz" "$1.gz" "$1.zst"; do
    if [ -f "$MODULE_TREE/$candidate" ]; then echo "$candidate"; return 0; fi
  done
  return 1
}

module_objects_of() {
  grep -rF --include=Makefile --include=Kbuild "obj-\$(CONFIG_$1)" sound drivers 2>/dev/null \
    | awk '{
        file = $0; sub(/:.*/, "", file); dir = file; sub(/\/[^\/]*$/, "", dir)
        line = $0; sub(/^[^:]*:/, "", line); sub(/^[^=]*=/, "", line)
        n = split(line, objs, "[ \t]+")
        for (i = 1; i <= n; i++) if (objs[i] ~ /\.o$/) { sub(/\.o$/, "", objs[i]); print "kernel/" dir "/" objs[i] ".ko" }
      }'
}

: > "$OUT/audio-coverage"
while read -r kind item; do
  case "$kind" in
    overlay)
      if [ -d "$OUT/overlays" ]; then
        [ -f "$OUT/overlays/$item.dtbo" ] || fail "overlays/$item.dtbo, named by the audio setups, was not built"
      fi
      echo "overlay $item" >> "$OUT/audio-coverage"
      ;;
    kconfig)
      grep -q "^CONFIG_$item=m$" .config || continue
      OBJECTS=$(module_objects_of "$item")
      [ -n "$OBJECTS" ] || fail "no Makefile builds a module for CONFIG_$item"
      for rel in $OBJECTS; do
        found=$(installed_module_for "$rel") || fail "CONFIG_$item=m but $rel is not in the installed module tree"
        echo "module $found" >> "$OUT/audio-coverage"
      done
      ;;
  esac
done < "$AUDIO_REQUIREMENTS"
rm -f "$AUDIO_REQUIREMENTS"

echo "[rt-kernel] built $KVER (bcm$FLAVOR, uname -v #$KBUILD_BUILD_VERSION): $(find "$OUT" -maxdepth 1 -name '*.dtb' | wc -l) dtbs, $(find "$OUT/root" -name '*.ko*' | wc -l) modules, $(grep -c '^module ' "$OUT/audio-coverage") audio modules and $(grep -c '^overlay ' "$OUT/audio-coverage") overlays checked"
