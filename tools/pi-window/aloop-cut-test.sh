#!/bin/sh
set -eu
DIR=$(cd "$(dirname "$0")" && pwd)
F=$DIR/fixtures/aloop-cut
OUT=$(sh "$DIR/aloop-cut-report.sh" "$F/pre-0.json" "$F/pre-1.json" "$F/post-0.json" "$F/post-1.json")
echo "$OUT" | grep -qx 'WITNESS late_delta pre=2400 post=800 | xrun_120s pre=130 post=6 | synth ready=true threaded=true shed=0' || { echo "$OUT"; echo "FAIL aloop-cut-report"; exit 1; }
echo "PASS aloop-cut-report (fixtures only; no board contact)"
