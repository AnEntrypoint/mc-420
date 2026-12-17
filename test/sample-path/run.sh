#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/sample-path
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/sample-path" test/sample-path/test.cpp src/dsp/sample_pool.cpp
"$OUT/sample-path"
