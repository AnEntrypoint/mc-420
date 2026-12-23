#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
CXX=${CXX:-g++}
DOC=docs/BASE-STATE.md

set -f
missing=0
for place in $(grep -rhoE '"/(etc|media|var|run|dev/shm|home|root|boot|tmp)/[^"]*"' src portal --include=*.h --include=*.cpp | tr -d '"' | sort -u); do
  grep -qF "$place" "$DOC" || { echo "FAIL $place is named in the code but $DOC does not say what a power-off does to it"; missing=1; }
done
[ "$missing" = 0 ] || exit 1
echo "PASS every file place named in the code is in $DOC"
for key in $(sed -n 's/.*kSettingsUntilPowerOff\[\] = {\(.*\)};.*/\1/p' portal/store.h | tr -d '",'); do
  grep -qF "$key" web/settings.json || { echo "FAIL $key is no setting of the page"; exit 1; }
  grep -qF "$key" "$DOC" || { echo "FAIL $DOC does not name $key"; exit 1; }
done

SCRATCH=/tmp
[ -d /dev/shm ] && [ -w /dev/shm ] && SCRATCH=/dev/shm
T=$(mktemp -d "$SCRATCH/base-state.XXXXXX")
trap 'rm -rf "$T"' EXIT
"$CXX" -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Wno-missing-field-initializers -Wno-format-truncation -pthread \
  -I portal -I src -I src/control -I src/storage test/base-state/test.cpp src/control/apc_grid.cpp src/control/apc_leds.cpp \
  src/storage/performance_store.cpp src/storage/daw_projects.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp src/dsp/surge_synth_stub.cpp \
  -Wl,--wrap=stat -lz -o "$T/base-state"
"$T/base-state" "$T/machine"
