#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${RUNNER_TEMP:-${TMPDIR:-/tmp}}/ble-midi-test
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$ROOT/src/control" -I "$ROOT/src/storage" "$ROOT/test/ble-midi/test.cpp" -o "$OUT"
"$OUT" "$(dirname "$OUT")"
if "$OUT" "$(dirname "$OUT")" --wrong-expectation >/dev/null 2>&1; then
    echo "FAIL the negative control passed: the release check cannot fail"
    exit 1
fi
echo "ok   the negative control fails as it must"
