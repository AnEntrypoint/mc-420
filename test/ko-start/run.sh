#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/ko-start
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -pthread ${ALSA_CFLAGS:-} -o "$OUT/ko-start" test/ko-start/test.cpp src/control/midi_clock.cpp
cc -O2 -Wall -Wextra -shared -fPIC -o "$OUT/vclock.so" tools/ko-sync/vclock.c -ldl -lm -lpthread
KO_VIRTUAL=1 KO_VIRTUAL_PROGRAM=ko-start LD_PRELOAD="$PWD/$OUT/vclock.so" "$OUT/ko-start"
