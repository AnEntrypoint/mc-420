#!/bin/sh
set -eu
OUT=${OUT:-build/dub-space}
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I src/dsp -o "$OUT/dub-space" test/dub-space/test.cpp
"$OUT/dub-space"
