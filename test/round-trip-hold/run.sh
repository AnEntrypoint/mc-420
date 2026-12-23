#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/round-trip-hold
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/round-trip-hold" test/round-trip-hold/test.cpp
"$OUT/round-trip-hold"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/gap-witness" test/round-trip-hold/gap-witness.cpp
"$OUT/gap-witness"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/late-block" test/round-trip-hold/late-block.cpp
"$OUT/late-block"
