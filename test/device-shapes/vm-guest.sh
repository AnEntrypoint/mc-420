#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ $# -eq 4 ] || { echo "usage: test/device-shapes/vm-guest.sh <aloop> <out-dir> <shape> <seconds>"; exit 2; }
ALOOP=$1; OUT=$2; SHAPE=$3; SECS=$4
mkdir -p "$OUT"
rm -f "$OUT/sweep-exit"
release=$(uname -r)
{
    echo "guest kernel $release, CONFIG_HZ=$(sed -n 's/^CONFIG_HZ=//p' "/boot/config-$release"), $(nproc) cpus, clocksource $(cat /sys/devices/system/clocksource/clocksource0/current_clocksource)"
    ip link set dev lo up
    if modprobe snd-aloop enable=1,1 index=0,1 id=LoopA,LoopB pcm_substreams=1; then
        cat /proc/asound/cards
        ONE_PERCENT_OF_BLOCKS=$(( SECS * 48000 / 64 / 100 ))
        env HOME=/tmp SHAPES_XRUN_BOUND="$ONE_PERCENT_OF_BLOCKS" SHAPES_AUDIO_CORE=2 SHAPES_USER_CORE=3 sh "$HERE/sweep.sh" "$ALOOP" "$OUT" "$SHAPE" "$SECS"
        echo $? > "$OUT/sweep-exit"
    else
        echo "modprobe snd-aloop failed in the guest"
        echo 3 > "$OUT/sweep-exit"
    fi
} > "$OUT/guest.log" 2>&1
dmesg > "$OUT/dmesg.log" 2>&1
