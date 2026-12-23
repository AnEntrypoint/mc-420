#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../../.." && pwd)
OUT="${1:-$REPO/../tmp/mc-420/hostsoak/direct}"
SECS="${2:-4200}"
ALOOP="${3:-}"
PY="${PYTHON:-/data/cache/venvs/ml/bin/python3}"
[ -x "$PY" ] || PY=python3
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
exec > "$OUT/run.log" 2>&1
finish() { echo "DIRECT_SOAK_DONE $1"; exit "$1"; }
for n in controlC10 pcmC10D0p pcmC10D0c pcmC10D1p pcmC10D1c; do
  [ -r "/dev/snd/$n" ] && [ -w "/dev/snd/$n" ] || { echo "no access to /dev/snd/$n"; finish 2; }
done
"$PY" -c 'import numpy' || finish 2
if [ -z "$ALOOP" ]; then
  RUN=$(cd "$REPO" && gh run list -w ko-rig -s success -L 1 --json databaseId --jq '.[0].databaseId')
  rm -rf "$OUT/bin"
  (cd "$REPO" && gh run download "$RUN" -n aloop-x86_64-glibc-head -D "$OUT/bin") || { echo "no hosted build to fetch"; finish 2; }
  ALOOP="$OUT/bin/aloop"
  chmod 755 "$ALOOP"
fi
if timeout 2 bash -c 'echo > /dev/tcp/127.0.0.1/9401' 2>/dev/null; then echo "another aloop already answers on tcp/9401"; finish 2; fi
echo "rtprio limit $(ulimit -r), memlock limit $(ulimit -l)"
export XDG_RUNTIME_DIR="/run/user/$(id -u)"
CARD=$(timeout 5 pw-cli ls Device 2>/dev/null | awk '/^\tid /{sub(",","",$2); id=$2} /alsa_card.platform-snd_aloop/{print id; exit}')
profile() { [ -n "$CARD" ] && timeout 5 pw-cli s "$CARD" Profile "{ index: $1, save: false }" > /dev/null 2>&1; }
WAS=$( [ -n "$CARD" ] && timeout 5 pw-cli enum-params "$CARD" Profile 2>/dev/null | awk '/Profile:index/{getline; print $2; exit}')
profile 0
APID=""; CPID=""
cleanup() {
  [ -n "$CPID" ] && kill -INT "$CPID" 2>/dev/null
  [ -n "$APID" ] && kill -INT "$APID" 2>/dev/null
  profile "${WAS:-1}"
}
trap cleanup EXIT
trap 'exit 143' INT TERM
sleep 2
sed -e 's/^instrument_device = .*/instrument_device = hw:Loopback,0/' -e 's/^audio_device = .*/audio_device = no_usb_gadget_on_this_host/' "$REPO/config/aloop.conf" > "$OUT/aloop.conf"
printf '\ninstrument_periods = 16\n' >> "$OUT/aloop.conf"
"$ALOOP" --config "$OUT/aloop.conf" > "$OUT/aloop.log" 2>&1 &
APID=$!
sleep 6
grep -m2 -E 'period|route' "$OUT/aloop.log"
kill -0 "$APID" 2>/dev/null || { tail -5 "$OUT/aloop.log"; finish 3; }
"$PY" "$HERE/direct.py" --out "$OUT/clicks.jsonl" --seconds "$((SECS + 10))" &
CPID=$!
sleep 3
kill -0 "$CPID" 2>/dev/null || finish 4
node "$HERE/driver.cjs" "$OUT" "$SECS"
rc=$?
kill -INT "$CPID" 2>/dev/null; wait "$CPID"; CPID=""
kill -INT "$APID" 2>/dev/null; wait "$APID"; arc=$?; APID=""
echo "aloop exit $arc"
"$PY" "$HERE/direct-report.py" "$OUT" > "$OUT/report.json" || rc=5
finish "$rc"
