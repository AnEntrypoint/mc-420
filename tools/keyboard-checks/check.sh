#!/bin/sh
HERE=$(cd "$(dirname "$0")" && pwd)
LOCK="node $HERE/../pi-lane/lock.js"
ME=keyboard-checks
PI=${PI_SHELL:-/data/workspace/tmp/mc-420/nb/ssh.sh}
SERVED=${PI_SERVED_TOOLS:-http://192.168.137.1:8080/pf-tools}
MINUTES=${1:-20}
LOG=${2:-/data/workspace/tmp/mc-420-link/keyboard-checks-$(date +%Y%m%d-%H%M%S).log}
$LOCK take $ME $((MINUTES + 3)) --pid=$$ || { echo "somebody else has the Pi; nothing was started"; exit 1; }
trap 'sleep 2; sh "$PI" "/tmp/keyboard-listener --restore"; $LOCK release $ME > /dev/null; echo "every message: $LOG"' EXIT
trap : INT TERM
sh "$PI" "wget -q -O /tmp/keyboard-listener.new $SERVED/keyboard-listener && chmod 755 /tmp/keyboard-listener.new && mv /tmp/keyboard-listener.new /tmp/keyboard-listener && exec nice -n 19 /tmp/keyboard-listener --seconds=$((MINUTES * 60))" | python3 -I -B "$HERE/judge.py" --log="$LOG"
