#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/loop-arm-lead
mkdir -p "$OUT"
SOURCES="test/loop-arm-lead/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp"
g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -o "$OUT/loop-arm-lead" $SOURCES
"$OUT/loop-arm-lead"
