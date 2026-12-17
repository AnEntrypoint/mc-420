#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/duplex-drift
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/duplex-drift" test/duplex-drift/test.cpp
"$OUT/duplex-drift"
