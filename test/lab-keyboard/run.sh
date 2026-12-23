#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${RUNNER_TEMP:-${TMPDIR:-/tmp}}/lab-keyboard-test
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$ROOT/src/control" -I "$ROOT/src/storage" "$ROOT/test/lab-keyboard/test.cpp" -o "$OUT/test" -pthread
"$OUT/test" "$OUT"
if "$OUT/test" "$OUT" --wrong-expectation >/dev/null 2>&1; then
    echo "FAIL the negative control passed: a door that is always open would go unseen"
    exit 1
fi
echo "ok   the negative control fails as it must"
