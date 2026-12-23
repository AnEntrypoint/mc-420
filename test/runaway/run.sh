#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/runaway}
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src/dsp -o "$OUT/runaway" test/runaway/test.cpp
"$OUT/runaway"
