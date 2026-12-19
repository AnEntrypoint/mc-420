#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/playback-pacing
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/playback-pacing" test/playback-pacing/test.cpp
"$OUT/playback-pacing"
