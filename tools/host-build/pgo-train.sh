#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
[ $# -ge 2 ] || { echo "usage: pgo-train.sh <instrumented aloop> <build dir> [jam seconds] [instrumented surge_bench]"; exit 2; }
ALOOP=$1
BUILD=$(CDPATH= cd -- "$2" && pwd)
SECS=${3:-120}
SURGE_BENCH=${4:-}
SEED=${ALOOP_PGO_SEED:-1}
OUT=$BUILD/pgo-train
ARCHIVE=$BUILD/aloop-pgo-profile.tar.gz
command -v python3 > /dev/null || { echo "pgo-train.sh: the KO rig jam needs python3"; exit 1; }
CORES=$(getconf _NPROCESSORS_ONLN)
export KO_AUDIO_CORE=${KO_AUDIO_CORE:-$(( CORES > 1 ? 1 : 0 ))}
export KO_USER_CORE=${KO_USER_CORE:-$(( CORES > 2 ? 2 : 0 ))}
export KO_VIRTUAL=${KO_VIRTUAL-1}
find "$BUILD" -name '*.gcda' -exec rm -f {} +
rm -rf "$OUT" "$ARCHIVE"
mkdir -p "$OUT/home"
sh "$ROOT/tools/ko-sync/jam.sh" "$ALOOP" "$OUT/jam" "$SECS" "$SEED" || echo "pgo-train.sh: the jam report did not finish; the profile is what aloop wrote on exit"
JAM_ACTIONS=$(grep -c '"did"' "$OUT/jam/jam.jsonl" 2> /dev/null || true)
[ "${JAM_ACTIONS:-0}" -gt 0 ] || { tail -n 60 "$OUT/jam/aloop.log"; echo "pgo-train.sh: the jam played nothing on aloop (see $OUT/jam), so the profile would be of an idle aloop"; exit 1; }
JAM_PROFILES=$(find "$BUILD" -name '*.gcda' | wc -l)
[ "$JAM_PROFILES" -gt 0 ] || { tail -n 60 "$OUT/jam/aloop.log"; echo "pgo-train.sh: the jam left no profile under $BUILD"; exit 1; }
if [ -n "$SURGE_BENCH" ]; then
  HOME="$OUT/home" "$SURGE_BENCH" 4 64 48000 16 0 > "$OUT/surge-bench-engines.txt"
  HOME="$OUT/home" "$SURGE_BENCH" 8 64 48000 4 1 > "$OUT/surge-bench-worker.txt"
fi
(cd "$BUILD" && find . -name '*.gcda' | LC_ALL=C sort > "$OUT/profiles.txt" && tar czf "$ARCHIVE" -T "$OUT/profiles.txt")
echo "pgo-train.sh: $(wc -l < "$OUT/profiles.txt") profiles ($JAM_PROFILES from a $SECS s jam with seed $SEED and $JAM_ACTIONS actions${SURGE_BENCH:+, then surge_bench}) in $ARCHIVE"
