#!/bin/sh
set -u
ROOT=""
OUT=""
HOST=192.168.137.100
VARIANTS="960 192 adaptive"
CYCLES=4
PROBE=15
LAST_CYCLES=""
for a in "$@"; do
  case "$a" in
    --root=*) ROOT=${a#*=} ;;
    --out=*) OUT=${a#*=} ;;
    --host=*) HOST=${a#*=} ;;
    --variants=*) VARIANTS=$(echo "${a#*=}" | tr ',' ' ') ;;
    --cycles=*) CYCLES=${a#*=} ;;
    --probe=*) PROBE=${a#*=} ;;
    --last-cycles=*) LAST_CYCLES=${a#*=} ;;
    *) echo "unknown arg $a"; exit 2 ;;
  esac
done
[ -n "$ROOT" ] && [ -n "$OUT" ] || { echo "usage: tools/audio/netboot-ab.sh --root=<served netboot root> --out=<dir> [--host=192.168.137.100] [--variants=960,192,adaptive] [--cycles=4] [--probe=15] [--last-cycles=N]"; exit 2; }
REPO=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
PYTHON=${PYTHON:-python3}
PI_TOKEN=$(sed -n 's/^[[:space:]]*token[[:space:]]*=[[:space:]]*//p' "$REPO/config/aloop.conf" | head -n1)
PI_HOST=$HOST
export PI_TOKEN PI_HOST
mkdir -p "$OUT"

status() {
  node -e '
const s = require("dgram").createSocket("udp4");
const t = setTimeout(() => { s.close(); }, 1500);
s.on("message", (m) => { clearTimeout(t); process.stdout.write(m.toString()); s.close(); });
s.send("status", 4445, process.argv[1]);
' "$HOST"
}

wait_for() {
  deadline=$(( $(date +%s) + $2 ))
  while [ "$(date +%s)" -lt "$deadline" ]; do
    s=$(status)
    if [ "$1" = up ] && [ -n "$s" ]; then return 0; fi
    if [ "$1" = down ] && [ -z "$s" ]; then return 0; fi
    sleep 2
  done
  return 1
}

last=$(echo $VARIANTS | awk '{print $NF}')
for v in $VARIANTS; do
  [ -f "$ROOT/aloop.apkovl.$v.tar.gz" ] || { echo "missing $ROOT/aloop.apkovl.$v.tar.gz"; echo "AB_DONE 2"; exit 2; }
  cp -p "$ROOT/aloop.apkovl.$v.tar.gz" "$ROOT/.aloop.apkovl.swap"
  mv "$ROOT/.aloop.apkovl.swap" "$ROOT/aloop.apkovl.tar.gz"
  t0=$(date +%s)
  if [ -n "$(status)" ]; then
    node "$REPO/image/aloop-reboot.js" > /dev/null
    wait_for down 120 || { echo "$v: the device did not go down after REBOOT"; echo "AB_DONE 1"; exit 1; }
  fi
  wait_for up 300 || { echo "$v: no telemetry within 300 s of the reboot"; echo "AB_DONE 1"; exit 1; }
  echo "$v: telemetry answers $(( $(date +%s) - t0 )) s after the reboot"
  sleep 20
  status | $PYTHON -c 'import json,sys; j=json.load(sys.stdin); print("  gate", j.get("playback_gate_samples"), "servo rt", j.get("servo_roundtrip_samples"), "alsa rt", j.get("alsa_roundtrip_samples"), "xruns", j.get("xruns"), "stalls", j.get("stalls"))'
  n=$CYCLES
  [ "$v" = "$last" ] && [ -n "$LAST_CYCLES" ] && n=$LAST_CYCLES
  node "$REPO/tools/audio/scarlett-session.cjs" --out="$OUT/$v" --host="$HOST" --cycles="$n" --probe="$PROBE" || { echo "AB_DONE 1"; exit 1; }
  $PYTHON "$REPO/tools/audio/scarlett-analyze.py" "$OUT/$v" > "$OUT/$v/analysis.json"
  $PYTHON -c 'import json,sys; a=json.load(open(sys.argv[1])); t=a["telemetry"]; print("  probes", [ (p["phase"], p["median_ms"], p["mad_ms"]) for p in a["probe_latency_by_phase"] ], "creep", a["latency_creep_ms"]); print("  gate", t.get("playback_gate_samples"), "alsa rt", t.get("alsa_roundtrip_samples"), "xruns", t.get("xruns"))' "$OUT/$v/analysis.json"
done
echo "AB_DONE 0"
