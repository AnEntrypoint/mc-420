#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ $# -eq 3 ] || { echo "usage: tools/ko-sync/matrix.sh <aloop> <out-dir> <seconds>"; exit 2; }
ALOOP=$1; OUT=$2; SECS=$3
mkdir -p "$OUT"
n=0
start() {
  name=$1; shift
  n=$((n + 1))
  KO_AUDIO_CORE=$((3 + n)) KO_USER_CORE=$((8 + n)) sh "$HERE/run.sh" "$ALOOP" "$OUT/$name" "$SECS" KO_PORT_OFFSET=$((10000 + 3 * n)) "$@" > "$OUT/$name.txt" 2>&1 &
}
start quiet KO_FLOOD=0
start flood KO_FLOOD=1000
start skew KO_FLOOD=1000 KO_PPM=100
start audio-stalls KO_FLOOD=1000 KO_AUDIO_STALL_EVERY_S=20 KO_AUDIO_STALL_MS=70
start clock-stalls KO_FLOOD=1000 KO_CLOCK_STALL_EVERY=600 KO_CLOCK_STALL_MS=180
start port-full KO_FLOOD=1000 KO_FULL_EVERY=1500
wait
for f in quiet flood skew audio-stalls clock-stalls port-full; do printf '%s: ' "$f"; tail -1 "$OUT/$f.txt"; done
grep -L '"verdict": "PASS"' "$OUT"/*/report.json | grep -q . && echo "KO_MATRIX FAIL" || echo "KO_MATRIX PASS"
