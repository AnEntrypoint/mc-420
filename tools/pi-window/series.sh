#!/bin/bash
set -u
OUT=$1; PREVIOUS=$2; shift 2
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
i=0
for entry in "$@"; do
  i=$((i + 1))
  IFS=: read -r config flood tune <<< "$entry"
  tune=${tune:-none}
  name=$i-$config-$flood-$tune
  printf 'echo "== log %s"; cat %s\nnohup sh /tmp/midi-ab.sh 4 %s %s %s > /tmp/s-%s.log 2>&1 &\necho started\n' "$PREVIOUS" "$PREVIOUS" "$config" "$flood" "$tune" "$name" > "$OUT/start.sh"
  timeout 60 bash "$HERE/window.sh" "$OUT/start.sh" 2>&1
  sh "$HERE/capture.sh" "$OUT/$name.raw" 75
  echo "captured $name"
  PREVIOUS=/tmp/s-$name.log
done
printf 'echo "== log %s"; cat %s\n' "$PREVIOUS" "$PREVIOUS" > "$OUT/start.sh"
timeout 60 bash "$HERE/window.sh" "$OUT/start.sh" 2>&1
