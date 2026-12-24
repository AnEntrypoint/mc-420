#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
[ $# -eq 4 ] || { echo "usage: tools/ko-sync/replay-witness.sh <aloop> <out-dir> <seconds> <seed>"; exit 2; }
ALOOP=$1; SECS=$3; SEED=$4
mkdir -p "$2"
OUT=$(CDPATH='' cd -- "$2" && pwd)
KO_VIRTUAL=1
export KO_VIRTUAL
play() {
  where=$OUT/$1; shift
  mkdir -p "$where"
  sh "$HERE/jam.sh" "$ALOOP" "$where" "$SECS" "$SEED" ALOOP_SHARED_POOL="$where/pool" "$@" > "$where/said.txt" 2>&1 || { tail -40 "$where/said.txt"; echo "the rig failed in $where"; exit 1; }
}
play played
KO_FLIGHT=$OUT/played/pool
export KO_FLIGHT
KO_PLAYER=replay.py ALOOP_SHARED_POOL=$OUT/replayed/pool play replayed KO_REPORT=analyze.py
python3 "$HERE/flight.py" "$OUT/played/pool-flight-blocks" "$OUT/replayed/pool-flight-blocks" || exit 1
KO_REPLAY_DROPS=${KO_REPLAY_DROPS:-12} KO_PLAYER=replay.py ALOOP_SHARED_POOL=$OUT/one-dropped/pool play one-dropped KO_REPORT=analyze.py
if python3 "$HERE/flight.py" "$OUT/played/pool-flight-blocks" "$OUT/one-dropped/pool-flight-blocks"; then
  echo "a replay without one of its presses was called the same"
  exit 1
fi
echo "replay-witness: the replay is the jam, and one press less is not"
