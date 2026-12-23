#!/bin/sh
set -eu
OUT=${OUT:-build/stations}
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I . -o "$OUT/stations" test/stations/test.cpp
"$OUT/stations"
