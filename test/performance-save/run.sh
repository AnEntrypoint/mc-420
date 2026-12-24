#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/performance-save}
mkdir -p "$OUT"
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror ${SANITIZE:-} -pthread -I src -o "$OUT/harness" test/performance-save/harness.cpp \
  src/storage/performance_store.cpp src/storage/daw_projects.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp src/control/apc_leds.cpp -lz
"$OUT/harness" "$@"
