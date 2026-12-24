#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/loop-own-sound}
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/loop-own-sound" test/loop-own-sound/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/loop-own-sound"
