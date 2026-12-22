#!/bin/sh
set -eu
[ $# -eq 3 ] || { echo "usage: test/display-beat/build.sh <out-dir> <commit at the quarter frame rate> <commit that polled every other vblank>"; exit 2; }
mkdir -p "$1"
OUT=$(CDPATH= cd -- "$1" && pwd)
cd "$(dirname "$0")/../.."
rig() {
    g++ -std=c++17 -O2 -Wall -Wextra -U_FORTIFY_SOURCE -pthread -I "$1" -o "$2" test/display-beat/rig.cpp \
        "$1/display/display.cpp" "$1/display/drivers.cpp" "$1/display/gui.cpp" "$1/display/status.cpp" "$1/display/text_layout.cpp" "$1/display/canvas.cpp"
}
earlier() {
    mkdir -p "$OUT/$1"
    git archive "$2" src/display src/dsp/audio_thread.h src/dsp/playback_pacing.h src/storage/save_status.h | tar -x -C "$OUT/$1"
    rig "$OUT/$1/src" "$OUT/rig-$1"
}
earlier quarter "$2" &
earlier polled "$3" &
rig src "$OUT/rig-after" &
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I src -o "$OUT/units" test/display-beat/units.cpp \
    src/display/drivers.cpp src/display/gui.cpp src/display/status.cpp src/display/text_layout.cpp src/display/canvas.cpp
wait
ls "$OUT/rig-quarter" "$OUT/rig-polled" "$OUT/rig-after" "$OUT/units"
