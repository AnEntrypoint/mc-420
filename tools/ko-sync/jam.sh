#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
[ $# -ge 4 ] || { echo "usage: tools/ko-sync/jam.sh <aloop> <out-dir> <seconds> <seed> [KO_NAME=value ...]"; exit 2; }
ALOOP=$1; OUT=$2; SECS=$3; SEED=$4; shift 4
for setting; do case $setting in KO_VIRTUAL=*) KO_VIRTUAL=${setting#KO_VIRTUAL=}; export KO_VIRTUAL;; esac; done
OFFSET=${KO_PORT_OFFSET:-10000}
mkdir -p "$OUT"
OUT=$(CDPATH='' cd -- "$OUT" && pwd)
rm -f "$OUT/apc.fifo" "$OUT/bytes.log.windows" "$OUT/jam.jsonl" "$OUT/vclock.sock"
if [ "${KO_VIRTUAL:-}" = 1 ]; then
  KO_VIRTUAL_SOCKET=$OUT/vclock.sock
  export KO_VIRTUAL_SOCKET
  KO_REPORT="${KO_REPORT:-jam-report.py}" sh "$HERE/run.sh" "$ALOOP" "$OUT" $((SECS + 30)) KO_PORT_OFFSET="$OFFSET" KO_VIRTUAL_SEED="$SEED" "$@" &
else
  mkfifo "$OUT/apc.fifo"
  KO_REPORT="${KO_REPORT:-jam-report.py}" sh "$HERE/run.sh" "$ALOOP" "$OUT" $((SECS + 30)) KO_PORT_OFFSET="$OFFSET" KO_APC_FIFO="$OUT/apc.fifo" "$@" &
fi
RUN=$!
PID=
for _ in $(seq 1 50); do
  sleep 0.2
  PID=$(pgrep -xf "${KO_ALOOP_PROCESS:-$ALOOP} --config $OUT/aloop.conf") && break
done
[ -n "$PID" ] || { echo "aloop did not start"; exit 1; }
python3 "$HERE/${KO_PLAYER:-jam.py}" "$OUT" $((4445 + OFFSET)) "$SECS" "$SEED" "$PID"
PLAYED=$?
if [ "${KO_VIRTUAL:-}" != 1 ] || [ "$PLAYED" != 0 ]; then
  kill -INT "$PID"
fi
wait "$RUN"
CRASHED=0
python3 "$HERE/crash-frames.py" "$OUT/aloop.log" || CRASHED=1
[ "${KO_PLAY:-}" != 1 ] || python3 "$HERE/play-report.py" "$OUT"
[ "$CRASHED" = 0 ] && [ "$PLAYED" = 0 ]
