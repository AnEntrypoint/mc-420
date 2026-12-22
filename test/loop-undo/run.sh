#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/loop-undo
mkdir -p "$OUT"
SOURCES="test/loop-undo/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp"
g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -o "$OUT/loop-undo-asan" $SOURCES
"$OUT/loop-undo-asan"
g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -fsanitize=thread -pthread -o "$OUT/loop-undo-tsan" $SOURCES
"$OUT/loop-undo-tsan"
