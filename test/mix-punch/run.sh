#!/bin/sh
set -eu
OUT=${OUT:-build/mix-punch}
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I src/dsp -o "$OUT/mix-punch" test/mix-punch/test.cpp
"$OUT/mix-punch"
