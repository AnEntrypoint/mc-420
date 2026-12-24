#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/playback-pacing-cache
mkdir -p "$OUT"
g++ -std=c++17 -O3 -DNDEBUG -fno-math-errno -fno-trapping-math -Wall -Wextra -Werror -o "$OUT/differential" test/playback-pacing-cache/differential.cpp
"$OUT/differential"
