#!/bin/sh
set -u
[ $# -eq 2 ] || { echo "usage: test/display-beat/scanout.sh <build-dir> <seconds>, as root with vkms"; exit 2; }
BUILD=$1; SECS=$2
rm -f "$BUILD/scanout-done"
{
    modprobe vkms || { echo "no vkms module"; exit 3; }
    udevadm settle 2>/dev/null || sleep 2
    ls -l /dev/dri /dev/fb0
    cat /proc/fb /sys/class/drm/*/status
    for version in quarter polled after; do
        : > "$BUILD/kms-$version.jsonl"
        "$BUILD/rig-$version" kms "$SECS" playing >> "$BUILD/kms-$version.jsonl"
        for scene in stopped idle; do "$BUILD/rig-$version" kms 20 "$scene" >> "$BUILD/kms-$version.jsonl"; done
        cat "$BUILD/kms-$version.jsonl"
    done
    echo done > "$BUILD/scanout-done"
} > "$BUILD/scanout.log" 2>&1
dmesg | tail -n 60 > "$BUILD/dmesg.log" 2>&1
