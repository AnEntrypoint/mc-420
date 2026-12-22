#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
WORK=${1:?usage: tools/pi-lane/check-helpers.sh <scratch dir>}
CC=${CC:-cc}
mkdir -p "$WORK/bin"
PI_LANE_LINK='' sh "$HERE/build-helpers.sh" "$WORK" >/dev/null
"$CC" -O2 -Wall -Wextra -pthread -o "$WORK/block-thread" "$HERE/fixtures/block-thread.c"
FIXTURE="$HERE/fixtures/pi5-pmic-read-adc.txt"
cat > "$WORK/bin/vcgencmd" <<EOF
#!/bin/sh
[ "\$1" = pmic_read_adc ] && exec cat '$FIXTURE'
exit 1
EOF
chmod 755 "$WORK/bin/vcgencmd"
EXPECTED=$(awk -F'[=(]' '/^ *EXT5V_V volt\(/ { printf "%.3f", $3 + 0 }' "$FIXTURE")
GOT=$(PATH="$WORK/bin:$PATH" "$WORK/power-sampler" 2 1 --json | node -e '
  const rows = require("fs").readFileSync(0, "utf8").trim().split("\n").map((l) => JSON.parse(l));
  if (rows.some((r) => Object.keys(r).some((k) => /watt/.test(k)))) process.exit(1);
  process.stdout.write(rows.find((r) => Number.isFinite(r.t)).ext5v_v.toFixed(3));')
[ -n "$EXPECTED" ] && [ "$GOT" = "$EXPECTED" ] || { echo "EXT5V read $GOT, the fixture says $EXPECTED"; exit 1; }
echo "PASS power-sampler reads the Pi 5 EXT5V supply from pmic_read_adc and reports no watts: $GOT V"
printf '#!/bin/sh\nexit 1\n' > "$WORK/bin/vcgencmd"
NONE=$(PATH="$WORK/bin:$PATH" "$WORK/power-sampler" 1 1 --json | head -1)
case $NONE in *'"ext5v_v":null}') echo "PASS a board without pmic_read_adc reports ext5v_v null" ;; *) echo "EXT5V read without a PMIC: $NONE"; exit 1 ;; esac
if [ "$(id -u)" = 0 ]; then AS_ROOT=; elif sudo -n true 2>/dev/null; then AS_ROOT="sudo -n"; else echo "SKIP pmu-blocks needs root or perf_event_paranoid <= 1 here"; exit 0; fi
"$WORK/block-thread" 8 1 >/dev/null &
PID=$!
sleep 1
OUT=$($AS_ROOT "$WORK/pmu-blocks" --pid="$PID" --core=1 --seconds=4 --json | tail -1)
kill "$PID" 2>/dev/null || true
echo "$OUT" | node -e '
  const r = JSON.parse(require("fs").readFileSync(0, "utf8"));
  const ok = r.mode === "switch" && r.pinned_core === 1 && Math.abs(r.voluntary_per_s - 750) < 40 && r.instructions.max > 3 * r.instructions.p50 && r.cycles.p50 > 0 && Math.abs(r.blocks_per_s - 750) < 40 && r.cycles_per_s > 0;
  console.log((ok ? "PASS" : "FAIL") + " pmu-blocks finds the pinned block thread and reads per-block counts: " + JSON.stringify(ok ? { mode: r.mode, blocks_per_s: r.blocks_per_s, cycles_per_s: r.cycles_per_s, cycles: r.cycles, instructions: r.instructions } : r));
  process.exit(ok ? 0 : 1);'
