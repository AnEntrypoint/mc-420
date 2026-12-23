#!/bin/sh
set -eu
OUT=${OUT:-build/pre-stage-seams}
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I src/dsp -I effects/home/faust -o "$OUT/seams" test/pre-stage-seams/test.cpp
"$OUT/seams"
