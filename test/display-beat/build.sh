#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: test/display-beat/build.sh <out-dir> <commit before the beat line>"; exit 2; }
mkdir -p "$1"
OUT=$(CDPATH= cd -- "$1" && pwd)
cd "$(dirname "$0")/../.."
mkdir -p "$OUT/before"
git archive "$2" src/display src/dsp/audio_thread.h src/dsp/playback_pacing.h src/storage/save_status.h | tar -x -C "$OUT/before"
rig() {
    g++ -std=c++17 -O2 -Wall -Wextra -U_FORTIFY_SOURCE -pthread -I "$1" -o "$2" test/display-beat/rig.cpp \
        "$1/display/display.cpp" "$1/display/drivers.cpp" "$1/display/gui.cpp" "$1/display/status.cpp" "$1/display/text_layout.cpp" "$1/display/canvas.cpp"
}
rig "$OUT/before/src" "$OUT/rig-before" &
rig src "$OUT/rig-after" &
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I src -o "$OUT/units" test/display-beat/units.cpp \
    src/display/drivers.cpp src/display/gui.cpp src/display/status.cpp src/display/text_layout.cpp src/display/canvas.cpp
wait
ls "$OUT/rig-before" "$OUT/rig-after" "$OUT/units"
