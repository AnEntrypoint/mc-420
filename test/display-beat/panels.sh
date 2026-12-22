#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: sudo test/display-beat/panels.sh <build-dir> <seconds>"; exit 2; }
BUILD=$1; SECS=$2
if [ "${IN_OWN_MOUNTS:-}" != 1 ]; then
    exec env IN_OWN_MOUNTS=1 unshare -m sh "$0" "$BUILD" "$SECS"
fi
FAKE_TTYS=$(mktemp -d)
mkdir -p "$FAKE_TTYS/ttyUSB9/device"
echo 223b > "$FAKE_TTYS/ttyUSB9/device/idVendor"
mount --bind "$FAKE_TTYS" /sys/class/tty
: > "$BUILD/before.jsonl"
: > "$BUILD/after.jsonl"
for panel in matrix crystalfontz hd44780 oled; do
    for version in before after; do
        "$BUILD/rig-$version" "$panel" "$SECS" | tee -a "$BUILD/$version.jsonl"
    done
    rm -f /dev/ttyUSB9
done
"$BUILD/rig-after" matrix "$SECS" "matrix_orbital_baud = 115200" | sed 's/"matrix"/"matrix at 115200"/' | tee -a "$BUILD/after.jsonl"
