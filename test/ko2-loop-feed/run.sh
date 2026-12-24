#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/ko2-loop-feed
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/ko2-loop-feed" test/ko2-loop-feed/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/ko2-loop-feed"
