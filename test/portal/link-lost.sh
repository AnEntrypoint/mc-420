#!/bin/sh
set -eu
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="${1:?usage: test/portal/link-lost.sh <scratch dir> [junit.xml, to plant the fault as well]}"
REPORT="${2:-}"
if unshare -Urn ip link set lo up 2>/dev/null; then ALONE="unshare -Urn"
elif sudo -n unshare -n ip link set lo up 2>/dev/null; then ALONE="sudo -n unshare -n"
else echo "SKIP: no network of its own may be made here; portal-instrument.yml runs this check outside the container"; exit 77; fi
mkdir -p "$OUT"
g++ -std=c++17 -O1 -Wall -Wextra -I "$REPO/src" -o "$OUT/simulator" "$REPO/test/portal/simulator.cpp" -pthread
played() { $ALONE "$(command -v node)" "$REPO/test/portal/link-lost.mjs" "$1" "$OUT/simulator" "$OUT/runs"; }
sh "$REPO/portal/build.sh" "$OUT/aloop-portal" -Werror
[ -n "$REPORT" ] || { played "$OUT/aloop-portal"; exit; }

testcase() { echo "<testcase name=\"$1\" status=\"$2\"><system-out></system-out></testcase>" >> "$REPORT"; }
: > "$REPORT"
if played "$OUT/aloop-portal"; then testcase "A browser whose link is lost lets go of what it holds" run
else testcase "A browser whose link is lost lets go of what it holds" fail; exit 1; fi

PLANTED="planted: a server that waits too long for a lost browser"
rm -rf "$OUT/broken"
mkdir "$OUT/broken"
cp -R "$REPO/portal" "$REPO/src" "$OUT/broken/"
sed -i 's/kWhileHolding{ 1, 1, 2, 3000 };/kWhileHolding{ 20, 5, 3, 15000 };/' "$OUT/broken/portal/http.h"
if cmp -s "$REPO/portal/http.h" "$OUT/broken/portal/http.h"; then echo "FAIL $PLANTED: it finds no place in portal/http.h"; testcase "$PLANTED" fail; exit; fi
sh "$OUT/broken/portal/build.sh" "$OUT/broken-portal" -Werror
if played "$OUT/broken-portal" > "$OUT/broken.log" 2>&1; then CAUGHT=fail
elif [ "$(grep -c '^FAIL' "$OUT/broken.log")" = 1 ] && grep -q '^FAIL a browser whose link is lost lets go within four and a half seconds' "$OUT/broken.log"; then CAUGHT=run
else CAUGHT=fail; fi
sed 's/^/  broken: /' "$OUT/broken.log"
testcase "$PLANTED" "$CAUGHT"
if [ "$CAUGHT" = run ]; then echo "PASS $PLANTED"; else echo "FAIL $PLANTED"; fi
