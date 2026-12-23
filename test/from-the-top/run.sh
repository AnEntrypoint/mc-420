#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/from-the-top}
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/from-the-top" test/from-the-top/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/from-the-top"
