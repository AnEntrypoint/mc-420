#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/click-free
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/click-free" test/click-free/test.cpp
"$OUT/click-free"
