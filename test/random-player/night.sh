#!/bin/sh
set -eu
FINDS=$1
MINUTES=$2
FIRST_SEED=$3
MACHINE=$4
SECONDS_A_SET=120
PLAYER=build/host-tests/glibc/random_player_sanitized
mkdir -p "$FINDS"
export FINDS
hands=$(nproc)
hand=0
players=""
while [ "$hand" -lt "$hands" ]; do
  seed=$((FIRST_SEED + (MACHINE * 100 + hand) * 1000000))
  "$PLAYER" search "$seed" "$MINUTES" "$SECONDS_A_SET" > "$FINDS/hand-$hand.txt" 2>&1 &
  players="$players $!"
  PLAYER=build/host-tests/glibc/random_player
  hand=$((hand + 1))
done
found=0
for player in $players; do wait "$player" || found=1; done
cat "$FINDS"/hand-*.txt
awk '/^random player:/ { for (i = 1; i < NF; i++) if ($(i + 1) == "hours") hours += $i; else if ($(i + 1) == "finds") finds += $i } END { printf "hands on this machine together: %.1f hours, %d finds\n", hours, finds; exit !(hours > 0) }' "$FINDS"/hand-*.txt
exit "$found"
