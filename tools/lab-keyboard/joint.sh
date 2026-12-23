#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
KO=$HERE/../ko-sync
[ $# -ge 2 ] || { echo "usage: tools/lab-keyboard/joint.sh <aloop> <out-dir> [joint.py options]" >&2; exit 2; }
ALOOP=$(CDPATH='' cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
mkdir -p "$2"
OUT=$(CDPATH='' cd -- "$2" && pwd)
shift 2
rm -rf "$OUT/first" "$OUT/second" "$OUT/run"
mkdir -p "$OUT/run"
SECONDS_AT_MOST=1500
start_script() {
  cat << EOF
mkdir -p "$OUT/$1"
rm -f "$OUT/$1/apc.fifo"
mkfifo "$OUT/$1/apc.fifo"
touch "$OUT/run/lab-keyboard"
[ -s "$OUT/run/remote-token" ] || (umask 077; python3 -c 'import secrets; print(secrets.token_hex(16))' > "$OUT/run/remote-token")
KO_AUDIO_CORE=${KO_AUDIO_CORE:-2} KO_USER_CORE=${KO_USER_CORE:-3} setsid nohup sh "$KO/run.sh" "$ALOOP" "$OUT/$1" $SECONDS_AT_MOST KO_APC_FIFO="$OUT/$1/apc.fifo" KO_RUN_DIR="$OUT/run" > "$OUT/$1.txt" 2>&1 < /dev/null &
for _ in \$(seq 1 100); do
  sleep 0.2
  pgrep -xf "$ALOOP --config $OUT/$1/aloop.conf" > /dev/null && exit 0
done
echo "aloop did not start"
exit 1
EOF
}
start_script first > "$OUT/start-first.sh"
{
  cat << EOF
pkill -INT -xf "$ALOOP --config $OUT/first/aloop.conf"
for _ in \$(seq 1 100); do
  pgrep -xf "$ALOOP --config $OUT/first/aloop.conf" > /dev/null || break
  sleep 0.1
done
EOF
  start_script second
} > "$OUT/restart.sh"
sh "$OUT/start-first.sh" || { tail -20 "$OUT/first.txt" "$OUT/first/aloop.log"; exit 1; }
python3 -u "$HERE/joint.py" --status-port 14445 --token-file "$OUT/run/remote-token" --restart "sh $OUT/restart.sh" "$@"
CODE=$?
pkill -INT -f "$ALOOP --config $OUT/"
rm -f "$OUT/run/remote-token"
if [ "$CODE" != 0 ]; then
  grep -h "midi\|lab-keyboard\|error\|SIG" "$OUT"/*/aloop.log | tail -40
fi
exit "$CODE"
