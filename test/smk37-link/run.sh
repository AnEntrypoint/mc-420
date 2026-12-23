#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${RUNNER_TEMP:-${TMPDIR:-/tmp}}/smk37-link-test
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wno-narrowing -x c++ -c "$ROOT/src/control/smk37_panel/smk37_panel.c" -o "$OUT/panel.o"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$ROOT/src/control" -I "$ROOT/src/storage" "$ROOT/test/smk37-link/test.cpp" "$OUT/panel.o" -o "$OUT/test"
"$OUT/test" "$ROOT/test/smk37-link/messages.txt"
if "$OUT/test" "$ROOT/test/smk37-link/messages.txt" --wrong-expectation >/dev/null 2>&1; then
    echo "FAIL the negative control passed: the replay cannot fail"
    exit 1
fi
echo "ok   the negative control fails as it must"
