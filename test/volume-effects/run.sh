#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/volume-effects}
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/volume-effects" test/volume-effects/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/volume-effects"
