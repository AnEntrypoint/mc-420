#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
CXX=${CXX:-g++}
FLAGS=${FLAGS:--std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -Wall -Wextra -Werror}
SCRATCH=/tmp
[ -d /dev/shm ] && [ -w /dev/shm ] && SCRATCH=/dev/shm
T=$(mktemp -d "$SCRATCH/pool-restart.XXXXXX")
trap 'rm -rf "$T"' EXIT
set -f
set -- $FLAGS
set +f
"$CXX" "$@" -I src/dsp test/pool-restart/test.cpp src/dsp/sample_pool.cpp -o "$T/pool-restart"
[ "${BUILD_ONLY:-0}" = 1 ] && exit 0
"$T/pool-restart" "$T"
