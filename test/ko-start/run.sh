#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/ko-start
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -pthread ${ALSA_CFLAGS:-} -o "$OUT/ko-start" test/ko-start/test.cpp src/control/midi_clock.cpp
"$OUT/ko-start"
