#!/bin/sh
set -u
cd "$(dirname "$0")/.." || exit 1
LANE=${1:?usage: test/host-tests/run.sh glibc|device|slow [ctest arguments]}
shift
BUILD=../build/host-tests/$LANE
if [ "$LANE" = slow ]; then
  sh ../tools/surge/fetch-surge.sh ../.host-tests/surge || exit 1
fi
cmake --preset "$LANE" || exit 1
cmake --build --preset "$LANE" -- -k 0 > "$BUILD/build.log" 2>&1
built=$?
if [ "$built" -ne 0 ]; then
  grep -E -B2 -A12 '^FAILED:' "$BUILD/build.log" | head -200
  echo "build: some targets failed to compile; their checks fail below"
fi
ctest --preset "$LANE" -j "$(nproc)" "$@"
tested=$?
command -v ccache > /dev/null && ccache --show-stats | grep -E 'Hits|Misses|Cache size' || true
[ "$tested" -eq 0 ] && [ "$built" -eq 0 ]
