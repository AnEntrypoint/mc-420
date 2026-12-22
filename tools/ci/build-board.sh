#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: build-board.sh <board> <netboot root: yes|no>" >&2; exit 2; }
BOARD=$1
NETBOOT=$2
DL="$PWD/dl"
SCRATCH=$(mktemp -d)
trap 'rm -rf "$SCRATCH"' EXIT
export BOARD ALOOP_BIN="$DL/bin/aloop" LV2_DIR="$DL/lv2" DELAYVERB_LV2_DIR="$DL/delayverb"
if [ "$BOARD" = opi-prime ]; then
  ARMBIAN_IMAGE="$DL/armbian/$(sed -n 's/^OPI_ARMBIAN_IMAGE=//p' kernel/opi.pin)"
  test -f "$ARMBIAN_IMAGE"
  test -f "$DL/rt/kernel.release"
  export ARMBIAN_IMAGE OPI_RT_KERNEL_DIR="$DL/rt"
else
  export RT_BOOT_DIR="$DL/rt-boot"
fi
chmod 755 "$ALOOP_BIN"
OUT="aloop-$BOARD.img" image/build-image.sh
image/validate-image.sh "aloop-$BOARD.img"
gzip -9 -k "aloop-$BOARD.img"
if [ "$NETBOOT" = yes ]; then
  OUT="aloop-netboot-$BOARD" image/build-netboot.sh
  image/validate-netboot.sh "aloop-netboot-$BOARD"
  tar -czf "aloop-netboot-$BOARD.tar.gz" "aloop-netboot-$BOARD"
fi
if [ "$BOARD" != opi-prime ]; then
  MTOOLSRC="$SCRATCH/mtoolsrc"
  printf 'drive z: file="%s/aloop-%s.img" offset=%s\n' "$PWD" "$BOARD" $((2048 * 512)) > "$MTOOLSRC"
  export MTOOLSRC
  rm -rf sd-boot-tree
  mkdir -p sd-boot-tree
  mcopy -s z:/ sd-boot-tree/
  (cd sd-boot-tree && zip -r -9 -q "../aloop-$BOARD-sdcard.zip" .)
fi
ls -la aloop-"$BOARD"*
