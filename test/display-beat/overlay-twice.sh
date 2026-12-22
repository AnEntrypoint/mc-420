#!/bin/sh
set -eu
WORK=$(mktemp -d)
cd "$WORK"
FIRMWARE=https://raw.githubusercontent.com/raspberrypi/firmware/stable/boot
status=0
for pair in bcm2710-rpi-3-b-plus:vc4-kms-v3d bcm2710-rpi-zero-2-w:vc4-kms-v3d bcm2711-rpi-4-b:vc4-kms-v3d-pi4 bcm2712-rpi-5-b:vc4-kms-v3d-pi5; do
    board=${pair%%:*}
    overlay=${pair##*:}
    curl -fsSL --retry 5 -o "$board.dtb" "$FIRMWARE/$board.dtb"
    curl -fsSL --retry 5 -o "$overlay.dtbo" "$FIRMWARE/overlays/$overlay.dtbo"
    fdtoverlay -i "$board.dtb" -o once.dtb "$overlay.dtbo"
    fdtoverlay -i once.dtb -o twice.dtb "$overlay.dtbo"
    for tree in once twice; do dtc -q -s -I dtb -O dts "$tree.dtb" | sed '/__fixups__\|__overrides__/d' > "$tree.dts"; done
    if diff once.dts twice.dts > difference; then
        echo "PASS $board: $overlay applied by the display and again by the hdmi audio setup gives the same tree"
    else
        echo "FAIL $board: applying $overlay twice changes the tree"
        head -40 difference
        status=1
    fi
done
exit $status
