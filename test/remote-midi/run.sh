#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/remote-midi
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -pthread -o "$OUT/remote-midi" test/remote-midi/test.cpp src/control/remote_control.cpp
"$OUT/remote-midi"
node test/remote-midi/datagrams.js
