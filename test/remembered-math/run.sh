#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/remembered-math
mkdir -p "$OUT"
g++ -O3 -std=c++17 -fno-math-errno -fno-trapping-math -Wall -Wextra -Werror -o "$OUT/remembered-math" test/remembered-math/test.cpp
"$OUT/remembered-math"
