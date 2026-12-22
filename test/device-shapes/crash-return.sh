#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
[ $# -eq 2 ] || { echo "usage: test/device-shapes/crash-return.sh <aloop> <out-dir>"; exit 2; }
ALOOP=$1; OUT=$2/crash-return
mkdir -p "$OUT"
sed -e 's/^instrument_device = .*/instrument_device = hw:LoopA,0/' -e 's/^audio_device = .*/audio_device = none_here/' \
    -e '/^ *iface_wait_sec/d' -e '/^ *instrument_periods/d' "$REPO/config/aloop.conf" > "$OUT/aloop.conf"
printf 'iface_wait_sec = 0\ninstrument_periods = %s\nhome_fx = %s\nuser_fx = %s\n' \
    "${CRASH_RETURN_PERIODS:-5}" "${SHAPES_AUDIO_CORE:-2}" "${SHAPES_USER_CORE:-3}" >> "$OUT/aloop.conf"
aplay -q -D hw:LoopA,1,0 -t raw -f S16_LE -r 48000 -c 2 /dev/zero > "$OUT/feeder.log" 2>&1 &
FEEDER=$!
arecord -q -D hw:LoopA,1,0 -t raw -f S16_LE -r 48000 -c 2 /dev/null > "$OUT/sink.log" 2>&1 &
SINK=$!
sleep 1
timeout -k 5 300 python3 "$HERE/crash_return.py" "$ALOOP" "$OUT" "$OUT/aloop.conf"
VERDICT=$?
kill "$FEEDER" "$SINK" 2>/dev/null
[ "$VERDICT" -eq 0 ] || for log in "$OUT"/aloop-*.log; do echo "== $log"; tail -n 60 "$log"; done
exit "$VERDICT"
