#!/bin/sh
set -eu
[ $# -eq 1 ] || { echo "usage: test/display-beat/overlay-twice.sh <dtmerge of raspberrypi/utils>"; exit 2; }
DTMERGE=$1
WORK=$(mktemp -d)
cd "$WORK"
FIRMWARE=https://raw.githubusercontent.com/raspberrypi/firmware/stable/boot
status=0
tree() { dtc -q -s -I dtb -O dts "$1.dtb" | sed '/^\t*phandle = /d; s/\( snd_bcm2835.enable_hdmi=0\)\1/\1/' > "$1.dts"; }
for pair in bcm2710-rpi-3-b-plus:vc4-kms-v3d bcm2710-rpi-zero-2-w:vc4-kms-v3d bcm2711-rpi-4-b:vc4-kms-v3d-pi4 bcm2712-rpi-5-b:vc4-kms-v3d-pi5; do
    board=${pair%%:*}
    overlay=${pair##*:}
    curl -fsSL --retry 5 -o "$board.dtb" "$FIRMWARE/$board.dtb"
    curl -fsSL --retry 5 -o "$overlay.dtbo" "$FIRMWARE/overlays/$overlay.dtbo"
    "$DTMERGE" "$board.dtb" audio.dtb "$overlay.dtbo"
    "$DTMERGE" "$board.dtb" display.dtb "$overlay.dtbo" cma-64
    "$DTMERGE" display.dtb both.dtb "$overlay.dtbo"
    for t in audio display both; do tree $t; done
    if ! grep -q 'size = <0x4000000>' display.dts; then
        echo "FAIL $board: cma-64 does not give 64 MiB"
        status=1
    fi
    if diff audio.dts both.dts > difference; then
        echo "PASS $board: with the hdmi audio setup the tree is the same as before the display loaded $overlay"
    else
        echo "FAIL $board: the display's $overlay changes the hdmi audio setup's tree"
        head -40 difference
        status=1
    fi
done
exit $status
