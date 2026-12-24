#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
[ $# -eq 6 ] || { echo "usage: test/device-shapes/run.sh <aloop> <out-dir> <duplex|split|split-named|playback|capture> <rate> <format> <seconds>"; exit 2; }
ALOOP=$1; OUT=$2; SHAPE=$3; RATE=$4; FORMAT=$5; SECS=$6
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
CAPTURE_CARD=LoopA
PLAYBACK_CARD=LoopA
PROC_ROOT=/proc/asound
INSTRUMENT=hw:LoopA,0
case $SHAPE in
    duplex) ;;
    split-named) CAPTURE_CARD=LoopB; INSTRUMENT='hw:LoopB,0|hw:LoopA,0' ;;
    split) CAPTURE_CARD=LoopB; PROC_ROOT=$OUT/asound; INSTRUMENT=hw:Unset,0 ;;
    playback) CAPTURE_CARD=; PROC_ROOT=$OUT/asound; INSTRUMENT=hw:Unset,0 ;;
    capture) PLAYBACK_CARD=; PROC_ROOT=$OUT/asound; INSTRUMENT=hw:Unset,0 ;;
    *) echo "unknown shape $SHAPE"; exit 2 ;;
esac
if [ "$PROC_ROOT" != /proc/asound ]; then
    sh "$HERE/proc-tree.sh" "$PROC_ROOT" ${PLAYBACK_CARD:+"$PLAYBACK_CARD:p"} ${CAPTURE_CARD:+"$CAPTURE_CARD:c"} || exit 2
fi
KERNEL_HZ=$(sed -n 's/^CONFIG_HZ=//p' "/boot/config-$(uname -r)" 2>/dev/null)
[ -n "$KERNEL_HZ" ] || KERNEL_HZ=250
PERIODS_SPANNING_SIX_JIFFIES=$(( (6 * RATE / KERNEL_HZ + 63) / 64 ))
[ "$PERIODS_SPANNING_SIX_JIFFIES" -ge 2 ] || PERIODS_SPANNING_SIX_JIFFIES=2
sed -e "s/^instrument_device = .*/instrument_device = $INSTRUMENT/" -e 's/^audio_device = .*/audio_device = none_here/' \
    -e "s/^sample_rate = .*/sample_rate = $RATE/" -e '/^ *iface_wait_sec/d' -e '/^ *instrument_periods/d' \
    "$REPO/config/aloop.conf" > "$OUT/aloop.conf"
printf '\niface_wait_sec = 0\ninstrument_periods = %s\nhome_fx = %s\nuser_fx = %s\n' \
    "$PERIODS_SPANNING_SIX_JIFFIES" "${SHAPES_AUDIO_CORE:-2}" "${SHAPES_USER_CORE:-3}" >> "$OUT/aloop.conf"
grep -qx 'iface_wait_sec = 0' "$OUT/aloop.conf" || { echo "the test's settings did not reach $OUT/aloop.conf"; exit 2; }
HOLDERS=
hold() {
    timeout -k 2 -s INT $((SECS + 40)) "$@" >> "$OUT/format-holders.log" 2>&1 &
    HOLDERS="$HOLDERS $!"
}
[ -z "$CAPTURE_CARD" ] || hold aplay -q -D "hw:$CAPTURE_CARD,1,0" -t raw -f "$FORMAT" -r "$RATE" -c 2 /dev/zero
[ -z "$PLAYBACK_CARD" ] || hold arecord -q -D "hw:$PLAYBACK_CARD,1,0" -t raw -f "$FORMAT" -r "$RATE" -c 2 /dev/null
sleep 1
env ALOOP_PROC_ROOT="$PROC_ROOT" timeout -k 5 -s INT $((SECS + 30)) "$ALOOP" --config "$OUT/aloop.conf" > "$OUT/aloop.log" 2>&1 &
ALOOP_PID=$!
python3 "$HERE/check.py" --shape "$SHAPE" --rate "$RATE" --format "$FORMAT" --seconds "$SECS" \
    --capture-card "$CAPTURE_CARD" --playback-card "$PLAYBACK_CARD" --kernel-hz "$KERNEL_HZ" \
    --periods "$PERIODS_SPANNING_SIX_JIFFIES" --xrun-bound "${SHAPES_XRUN_BOUND:-2}" --report "$OUT/shape-report.json"
VERDICT=$?
kill -INT "$ALOOP_PID" 2>/dev/null
wait "$ALOOP_PID"
for holder in $HOLDERS; do kill -INT "$holder" 2>/dev/null; done
wait
[ "$VERDICT" -eq 0 ] || tail -n 40 "$OUT/aloop.log"
exit "$VERDICT"
