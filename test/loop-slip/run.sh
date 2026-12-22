#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/loop-slip
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/loop-slip" test/loop-slip/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/loop-slip"
