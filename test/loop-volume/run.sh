#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/loop-volume
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/loop-volume" test/loop-volume/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/loop-volume"
