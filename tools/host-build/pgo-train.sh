#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
[ $# -ge 3 ] || { echo "usage: pgo-train.sh <instrumented aloop> <its object dir> <out dir> [seconds] [seed]"; exit 2; }
ALOOP=$1
OBJECTS=$2
OUT=$3
SECS=${4:-120}
SEED=${5:-1}
CORES=$(nproc)
export KO_AUDIO_CORE=${KO_AUDIO_CORE:-$(( CORES > 1 ? 1 : 0 ))}
export KO_USER_CORE=${KO_USER_CORE:-$(( CORES > 2 ? 2 : 0 ))}
find "$OBJECTS" -name '*.gcda' -delete
rm -rf "$OUT"
sh "$ROOT/tools/ko-sync/jam.sh" "$ALOOP" "$OUT" "$SECS" "$SEED" || echo "pgo-train.sh: the jam report did not finish; the profile is what aloop wrote on exit"
PROFILES=$(find "$OBJECTS" -name '*.gcda' | wc -l)
[ "$PROFILES" -gt 0 ] || { echo "pgo-train.sh: the jam left no profile under $OBJECTS"; exit 1; }
echo "pgo-train.sh: $PROFILES profiles from a $SECS s jam, seed $SEED"
