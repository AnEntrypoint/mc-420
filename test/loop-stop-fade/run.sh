#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/loop-stop-fade
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/loop-stop-fade" test/loop-stop-fade/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/loop-stop-fade"
