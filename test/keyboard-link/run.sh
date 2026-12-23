#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${RUNNER_TEMP:-${TMPDIR:-/tmp}}/keyboard-link-test
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$ROOT/src/control" -I "$ROOT/src" -I "$ROOT/src/storage" "$ROOT/test/keyboard-link/test.cpp" -o "$OUT/test"
"$OUT/test" "$ROOT/test/keyboard-link/messages.txt"
if "$OUT/test" "$ROOT/test/keyboard-link/messages.txt" --wrong-expectation >/dev/null 2>&1; then
    echo "FAIL the negative control passed: the replay cannot fail"
    exit 1
fi
echo "ok   the negative control fails as it must"
