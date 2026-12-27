#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH='' cd -- "$HERE/../.." && pwd)
[ $# -ge 4 ] || { echo "usage: tools/ko-sync/sanitize.sh <realtime|thread|address> <build dir> <out dir> <virtual seconds> [build-only]" >&2; exit 2; }
KIND=$1; BUILD=$2; OUT=$3; SECS=$4; ONLY=${5:-}
case $KIND in
  realtime) TYPE=RTSan;;
  thread) TYPE=TSan;;
  address) TYPE=ASan;;
  *) echo "sanitizer is realtime, thread or address, not $KIND" >&2; exit 2;;
esac
FLAGS=$KIND
[ "$KIND" != address ] || FLAGS=address,undefined,float-cast-overflow
SURGE=${ALOOP_SURGE_SOURCE:-$REPO/.surge-src}
sh "$REPO/tools/surge/fetch-surge.sh" "$SURGE"
mkdir -p "$BUILD"
COMMON="-G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DALOOP_LTO=OFF -DALOOP_SURGE_SOURCE=$SURGE"
LINK="-fsanitize=$FLAGS"
[ "$KIND" != thread ] || LINK="$LINK -Wl,--allow-multiple-definition"
if grep -q "ALOOP_SANITIZER_OF_$TYPE" "$REPO/src/CMakeLists.txt"; then
  # shellcheck disable=SC2086
  cmake -S "$REPO/src" -B "$BUILD" $COMMON -DCMAKE_BUILD_TYPE="$TYPE" -DCMAKE_EXE_LINKER_FLAGS="$LINK" > "$BUILD/configure.log" 2>&1 || { tail -30 "$BUILD/configure.log"; exit 1; }
else
  SANITIZE="-g -fno-omit-frame-pointer -fsanitize=$FLAGS"
  # shellcheck disable=SC2086
  cmake -S "$REPO/src" -B "$BUILD" $COMMON -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_FLAGS="$SANITIZE" \
    -DCMAKE_EXE_LINKER_FLAGS="$LINK" -DCMAKE_SHARED_LINKER_FLAGS="$LINK" -DCMAKE_MODULE_LINKER_FLAGS="$LINK" > "$BUILD/configure.log" 2>&1 || { tail -30 "$BUILD/configure.log"; exit 1; }
fi
cmake --build "$BUILD" --target aloop -j"$(nproc)" > "$BUILD/build.log" 2>&1 || { grep -E "FAILED|error:|undefined reference|ld:|ld.lld:" "$BUILD/build.log" | head -40; tail -40 "$BUILD/build.log"; exit 1; }
[ "$ONLY" != build-only ] || exit 0
rm -rf "$OUT"
mkdir -p "$OUT"
OUT=$(CDPATH='' cd -- "$OUT" && pwd)
ALOOP=$(CDPATH='' cd -- "$BUILD" && pwd)/aloop
ASAN_OPTIONS="halt_on_error=0:detect_leaks=0:verify_asan_link_order=0:allocator_release_to_os_interval_ms=-1:log_path=$OUT/report" \
UBSAN_OPTIONS="print_stacktrace=1:log_path=$OUT/report" \
RTSAN_OPTIONS="halt_on_error=false:suppressions=$HERE/rtsan.supp:log_path=$OUT/report" \
TSAN_OPTIONS="halt_on_error=0:suppressions=$HERE/tsan.supp:log_path=$OUT/report:atexit_sleep_ms=0:second_deadlock_stack=1:history_size=4" \
KO_VIRTUAL=1 KO_WALL_SECONDS=${KO_WALL_SECONDS:-1200} KO_VIRTUAL_RUNNING_GRACE_MS=600000 KO_VIRTUAL_BLOCKED_GRACE_MS=2000 \
  sh "$HERE/jam.sh" "$ALOOP" "$OUT/jam" "$SECS" "${KO_SANITIZER_SEED:-1}" > "$OUT/jam.txt" 2>&1 || true
python3 "$HERE/sanitizer-report.py" "$KIND" "$OUT"
