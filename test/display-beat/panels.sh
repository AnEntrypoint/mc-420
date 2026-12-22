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
for version in quarter polled after; do : > "$BUILD/$version.jsonl"; done
RESTING_SECS=20
export RIG_CPUS_AWAKE=1
for panel in matrix crystalfontz hd44780 oled; do
    for version in quarter polled after; do
        "$BUILD/rig-$version" "$panel" "$SECS" playing | tee -a "$BUILD/$version.jsonl"
        for scene in stopped idle; do
            "$BUILD/rig-$version" "$panel" "$RESTING_SECS" "$scene" | tee -a "$BUILD/$version.jsonl"
        done
    done
    rm -f /dev/ttyUSB9
done
for panel in matrix hd44780; do
    RIG_CPUS_AWAKE= "$BUILD/rig-after" "$panel" "$SECS" playing | sed "s/\"$panel\"/\"$panel, halting cpus\"/" | tee -a "$BUILD/after.jsonl"
done
"$BUILD/rig-after" matrix "$SECS" playing "matrix_orbital_baud = 115200" | sed 's/"matrix"/"matrix at 115200"/' | tee -a "$BUILD/after.jsonl"
