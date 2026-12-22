#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
CXX=${CXX:-g++}
BUILD=${1:-asan}
SCRATCH=/tmp
[ -d /dev/shm ] && [ -w /dev/shm ] && SCRATCH=/dev/shm
T=$(mktemp -d "$SCRATCH/loop-journal.XXXXXX")
trap 'rm -rf "$T"' EXIT
SOURCES="test/loop-journal/test.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp"
COMMON="-std=c++17 -O1 -g -fno-omit-frame-pointer -Wall -Wextra -Werror -pthread -I src/dsp"
case "$BUILD" in
asan)
    "$CXX" $COMMON -fsanitize=address,undefined -fno-sanitize-recover=all $SOURCES -o "$T/loop-journal"
    "$T/loop-journal" "$T" asan
    ;;
tsan)
    "$CXX" $COMMON -Wno-tsan -fsanitize=thread $SOURCES -o "$T/loop-journal"
    if command -v setarch >/dev/null 2>&1; then
        TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" setarch "$(uname -m)" -R "$T/loop-journal" "$T" tsan
    else
        TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" "$T/loop-journal" "$T" tsan
    fi
    ;;
*)
    echo "usage: $0 asan|tsan" >&2
    exit 2
    ;;
esac
