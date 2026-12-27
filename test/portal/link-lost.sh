#!/bin/sh
set -eu
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="${1:?usage: test/portal/link-lost.sh <scratch dir>}"
if unshare -Urn ip link set lo up 2>/dev/null; then ALONE="unshare -Urn"
elif sudo -n unshare -n ip link set lo up 2>/dev/null; then ALONE="sudo -n unshare -n"
else echo "SKIP: no network of its own may be made here; portal-instrument.yml runs this check outside the container"; exit 77; fi
mkdir -p "$OUT"
sh "$REPO/portal/build.sh" "$OUT/aloop-portal" -Werror
g++ -std=c++17 -O1 -Wall -Wextra -I "$REPO/src" -o "$OUT/simulator" "$REPO/test/portal/simulator.cpp" -pthread
$ALONE "$(command -v node)" "$REPO/test/portal/link-lost.mjs" "$OUT/aloop-portal" "$OUT/simulator" "$OUT/runs"
