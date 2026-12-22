#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
OUT=${1:?usage: tools/pi-lane/build-helpers.sh <out dir>  (CC and PI_LANE_LINK pick the compiler and link mode; default cc -static)}
CC=${CC:-cc}
LINK=${PI_LANE_LINK--static}
mkdir -p "$OUT"
"$CC" -O2 -Wall -Wextra ${LINK:+"$LINK"} -o "$OUT/power-sampler" "$HERE/../pi-window/power-sampler.c"
"$CC" -O2 -Wall -Wextra ${LINK:+"$LINK"} -o "$OUT/pmu-blocks" "$HERE/pmu-blocks.c"
ls -l "$OUT/power-sampler" "$OUT/pmu-blocks"
