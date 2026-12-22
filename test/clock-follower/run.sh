#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/clock-follower
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/clock-follower" test/clock-follower/test.cpp
"$OUT/clock-follower"
