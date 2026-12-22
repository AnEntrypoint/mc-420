#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/round-trip-hold
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/round-trip-hold" test/round-trip-hold/test.cpp
"$OUT/round-trip-hold"
