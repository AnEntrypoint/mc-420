#!/bin/sh
set -e
ROOT=/config/workspace/tmp/aloop-cut-2026-12-16
REPO=/config/workspace/mc-420
BIN=$ROOT/aloop-aarch64-musl
SHA=$ROOT/SHA256SUMS
APPROVED=$ROOT/APPROVED
BOARD=root@192.168.137.99
HOSTIP=192.168.137.99
KEY=$HOME/.ssh/opi_prime_test
WINDOW=120
SETTLE=3
SSHO="-i $KEY -o BatchMode=yes -o StrictHostKeyChecking=no -o ConnectTimeout=20"
LIVE=0
MODE=
SPACE=
usage() {
  echo "usage: sh aloop-cut.sh [--live] (--status | --space V | --keep-space | --rollback)" >&2
  echo "dry-run is the default: without --live nothing reaches the board" >&2
  exit 2
}
while [ $# -gt 0 ]; do
  case "$1" in
    --live) LIVE=1 ;;
    --status) MODE=status ;;
    --keep-space) MODE=swap ;;
    --rollback) MODE=rollback ;;
    --space) [ $# -ge 2 ] || usage; MODE=cut; SPACE=$2; shift ;;
    *) usage ;;
  esac
  shift
done
[ -n "$MODE" ] || usage
if [ "$MODE" = cut ]; then
  awk -v v="$SPACE" 'BEGIN { if (v == "" || v + 0 < 0 || v + 0 > 1) exit 1 }' || { echo "--space needs a number from 0 to 1" >&2; exit 2; }
fi
if [ "$LIVE" != 1 ]; then
  echo "dry-run ($MODE): nothing is sent to the board. With --live the steps are:"
  case "$MODE" in
    status) echo "  read only: pid, pidfile, wifi role, synth block of status.json" ;;
    cut) echo "  read: preflight (exactly one aloop process). WRITE: upload aloop.new; MIDI note 60 ch1 held for a pre and a post window; swap the binary and set synth_space to $SPACE in /etc/aloop.conf; restart aloop once. READ: status.json at both ends of each window." ;;
    swap) echo "  read: preflight. WRITE: upload aloop.new; MIDI note 60 ch1 held for a pre and a post window; swap the binary (config unchanged); restart aloop once. READ: status.json at both ends of each window." ;;
    rollback) echo "  WRITE: restore aloop.prev and aloop.conf.prev; restart aloop once." ;;
  esac
  echo "  every write also needs a line 'window <id>' in $APPROVED"
  exit 0
fi
rs() { ssh $SSHO "$BOARD" 'sh -s' "$@"; }
rcat() { ssh $SSHO "$BOARD" 'cat /run/aloop/status.json'; }
pidcheck() {
rs <<'EOF'
for p in /proc/[0-9]*; do [ "$(cat $p/comm 2>/dev/null)" = aloop ] && echo "pid $(basename $p)"; done
echo "pidfile $(cat /run/aloop.pid 2>/dev/null)"
echo "role $(cat /run/aloop/wifi_role 2>/dev/null)"
EOF
}
if [ "$MODE" = status ]; then
  pidcheck
  rcat | grep -o '"synth":{[^}]*}'
  exit 0
fi
if ! grep -q '^window ' "$APPROVED" 2>/dev/null; then
  echo "refused: no approved window in $APPROVED; $MODE is a write" >&2
  exit 3
fi
STAGE=$ROOT/runs/$(date -u +%Y%m%dT%H%M%SZ)
mkdir -p "$STAGE"
log() { echo "[cut] $*" | tee -a "$STAGE/log.txt"; }
verify() {
rs <<'EOF'
pid=$(cat /run/aloop.pid 2>/dev/null)
n=0
for p in /proc/[0-9]*; do [ "$(cat $p/comm 2>/dev/null)" = aloop ] && n=$((n + 1)); done
echo "aloop_procs $n pid $pid exe_sha $(sha256sum /proc/$pid/exe 2>/dev/null | cut -d' ' -f1)"
EOF
}
restart_once() {
rs "$1" <<'EOF'
OUT=$(rc-service aloop restart 2>&1) || true
echo "$OUT"
case "$OUT" in *"already started"*) rc-service aloop zap >/dev/null 2>&1 || true; rm -f /run/aloop.pid; rc-service aloop start 2>&1 || true ;; esac
i=0
while [ $i -lt 60 ]; do
  pid=$(cat /run/aloop.pid 2>/dev/null || echo 0)
  if [ "$pid" != "$1" ] && [ -d "/proc/$pid" ]; then echo "new_pid $pid"; exit 0; fi
  sleep 1
  i=$((i + 1))
done
echo "new_pid_timeout"
exit 1
EOF
}
window() {
  label=$1
  node "$REPO/test/hardware/midi-inject.js" "$HOSTIP" hold 60 $(( (WINDOW + SETTLE + 4) * 1000 )) 1 > "$STAGE/hold-$label.log" 2>&1 &
  HP=$!
  sleep "$SETTLE"
  grep -q "note-on" "$STAGE/hold-$label.log" || { log "abort: no held voice in the $label window"; exit 6; }
  rcat > "$STAGE/$label-0.json"
  sleep "$WINDOW"
  rcat > "$STAGE/$label-1.json"
  wait "$HP" || true
  log "window $label captured"
}
if [ "$MODE" = rollback ]; then
  OLD=$(pidcheck | sed -n 's/^pidfile //p')
  rs <<'EOF'
[ -f /opt/aloop/aloop.prev ] || { echo "no prev binary"; exit 3; }
mv /opt/aloop/aloop.prev /opt/aloop/aloop
[ -f /etc/aloop.conf.prev ] && mv /etc/aloop.conf.prev /etc/aloop.conf
echo "rolled_back_sha $(sha256sum /opt/aloop/aloop | cut -d' ' -f1)"
EOF
  restart_once "$OLD" | tee -a "$STAGE/log.txt"
  verify | tee -a "$STAGE/log.txt"
  exit 0
fi
[ -f "$BIN" ] || { echo "missing $BIN" >&2; exit 2; }
WANT=$(awk '/aloop-aarch64-musl$/ { print $1 }' "$SHA")
GOT=$(sha256sum "$BIN" | cut -d' ' -f1)
[ -n "$WANT" ] && [ "$WANT" = "$GOT" ] || { echo "binary does not match SHA256SUMS" >&2; exit 2; }
command -v node >/dev/null 2>&1 || { echo "node is missing on the host" >&2; exit 2; }
[ -f "$REPO/test/hardware/midi-inject.js" ] || { echo "midi-inject.js is missing" >&2; exit 2; }
PC=$(pidcheck)
NP=$(echo "$PC" | grep -c '^pid ' || true)
OLD=$(echo "$PC" | sed -n 's/^pidfile //p')
log "preflight $(echo "$PC" | tr '\n' ' ')"
[ "$NP" = 1 ] || { log "abort: $NP aloop processes, need exactly 1"; exit 4; }
ssh $SSHO "$BOARD" 'cat > /opt/aloop/aloop.new' < "$BIN"
RB=$(rs <<'EOF'
chmod 755 /opt/aloop/aloop.new && sha256sum /opt/aloop/aloop.new | cut -d' ' -f1
EOF
)
[ "$RB" = "$GOT" ] || { log "upload sha mismatch"; exit 3; }
log "uploaded aloop.new sha $RB"
window pre
rs "$SPACE" <<'EOF'
set -e
SP="$1"
cp -p /opt/aloop/aloop /opt/aloop/aloop.prev
mv /opt/aloop/aloop.new /opt/aloop/aloop
chmod 755 /opt/aloop/aloop
echo "swapped_sha $(sha256sum /opt/aloop/aloop | cut -d' ' -f1)"
if [ -n "$SP" ]; then
  cp -p /etc/aloop.conf /etc/aloop.conf.prev
  sed -i "/^ *synth_space *=/d" /etc/aloop.conf
  sed -i "/^\[synth\]/a synth_space = $SP" /etc/aloop.conf
  n=$(grep -c "^ *synth_space *=" /etc/aloop.conf || true)
  if [ "$n" != 1 ]; then cp -p /etc/aloop.conf.prev /etc/aloop.conf; echo "conf_failed"; exit 3; fi
  echo "conf_synth_space_lines $n"
fi
EOF
log "swap done (space argument: $SPACE; empty means kept)"
restart_once "$OLD" | tee -a "$STAGE/log.txt"
V=$(verify)
log "verify $V"
echo "$V" | grep -q 'aloop_procs 1 ' || { log "abort after restart: not one aloop process; rollback with --rollback"; exit 5; }
echo "$V" | grep -q "exe_sha $GOT" || { log "abort after restart: exe sha mismatch; rollback with --rollback"; exit 5; }
sleep 10
window post
sh "$REPO/tools/pi-window/aloop-cut-report.sh" "$STAGE/pre-0.json" "$STAGE/pre-1.json" "$STAGE/post-0.json" "$STAGE/post-1.json" | tee -a "$STAGE/log.txt"
log "done; rollback with --rollback"
