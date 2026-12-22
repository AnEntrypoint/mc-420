#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ $# -eq 4 ] || { echo "usage: test/device-shapes/sweep.sh <aloop> <out-dir> <shape> <seconds>"; exit 2; }
ALOOP=$1; OUT=$2; SHAPE=$3; SECS=$4
mkdir -p "$OUT"
: > "$OUT/$SHAPE.jsonl"
FAILED=0
for RATE in ${SHAPES_RATES:-48000 44100}; do
    for FORMAT in ${SHAPES_FORMATS:-S16_LE S24_LE S24_3LE S32_LE FLOAT_LE}; do
        RUN="$OUT/$SHAPE-$RATE-$FORMAT"
        sh "$HERE/run.sh" "$ALOOP" "$RUN" "$SHAPE" "$RATE" "$FORMAT" "$SECS" || FAILED=$((FAILED + 1))
        if [ -s "$RUN/shape-report.json" ]; then cat "$RUN/shape-report.json" >> "$OUT/$SHAPE.jsonl"; else printf '{"shape":"%s","rate":%s,"format":"%s","verdict":"no report"}\n' "$SHAPE" "$RATE" "$FORMAT" >> "$OUT/$SHAPE.jsonl"; fi
    done
done
python3 "$HERE/check.py" --table "$OUT/$SHAPE.jsonl"
echo "device-shapes $SHAPE: $FAILED failing runs"
[ "$FAILED" -eq 0 ]
