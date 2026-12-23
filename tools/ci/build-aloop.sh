#!/bin/sh
set -eu
BUILD=build
DIST=dist
PROFILE="$PWD/$DIST/aloop-pgo-profile.tar.gz"
START=$(date +%s)
SOURCE_DATE_EPOCH=$(git -C .deps/surge log -1 --format=%ct)
KO_VIRTUAL=1
export SOURCE_DATE_EPOCH KO_VIRTUAL
mkdir -p "$BUILD" "$DIST"
EXPECTED=""
if [ -f "$DIST/aloop.build" ] && [ -f "$DIST/aloop" ]; then
  EXPECTED=$(sha256sum "$DIST/aloop" | cut -d' ' -f1)
  cp "$DIST/aloop" "$BUILD/aloop.stored"
  echo "build-aloop.sh: rebuilding from the stored profile; the result must be byte-identical to $EXPECTED"
fi
section_digests() {
  for section in $(readelf -SW "$1" | sed -n 's/^ *\[ *[0-9]*\] \(\.[^ ]*\) .*/\1/p'); do
    objcopy -O binary --only-section="$section" "$1" "$BUILD/section.bin" 2> /dev/null || continue
    echo "$section $(sha256sum < "$BUILD/section.bin" | cut -c1-16)"
  done
}
configure() {
  cmake -S src -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DALOOP_SURGE_SOURCE="$PWD/.deps/surge" -DFETCHCONTENT_BASE_DIR="$PWD/.deps/fetchcontent" -DFETCHCONTENT_UPDATES_DISCONNECTED=ON \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "$@" > "$BUILD/configure.log" 2>&1 \
    || { tail -40 "$BUILD/configure.log"; exit 1; }
}
ccache -z > /dev/null
if [ -s "$PROFILE" ]; then
  echo "build-aloop.sh: training skipped, $PROFILE holds the profile of these sources"
else
  configure -DALOOP_PGO=generate -DALOOP_PGO_PROFILE=
  cmake --build "$BUILD" --target aloop_pgo_train
  cp "$BUILD/aloop-pgo-profile.tar.gz" "$PROFILE"
fi
ccache --print-stats > "$BUILD/ccache-generate-stats.txt"
configure -DALOOP_PGO=use -DALOOP_PGO_PROFILE="$PROFILE"
cmake --build "$BUILD" --target aloop surge_bench
cp "$BUILD/aloop" "$BUILD/surge_bench" "$DIST/"
PI_ARENA_MB=$(sed -n 's/.*int synthArenaMb = \([0-9]*\);.*/\1/p' src/dsp/audio_thread.h)
HOME="$BUILD" "$DIST/surge_bench" 4 64 48000 "$PI_ARENA_MB" 0 > "$BUILD/surge-bench-smoke.txt" || { grep -vE "allocs[= ]0$" "$BUILD/surge-bench-smoke.txt"; exit 1; }
gcc --version | head -n 1 > "$BUILD/gcc-version.txt"
readelf -p .comment "$DIST/aloop" | sed -n 's/^ *\[ *[0-9a-f]*\] *//p' > "$BUILD/comment.txt"
ccache --evict-older-than "$(( $(date +%s) - START + 60 ))s" > /dev/null
ccache -s > "$BUILD/ccache-summary.txt"
BUILT=$(sha256sum "$DIST/aloop" | cut -d' ' -f1)
echo "build-aloop.sh: aloop $BUILT from $(tar tzf "$PROFILE" | grep -c '\.gcda$') profiles; .comment: $(tr '\n' ';' < "$BUILD/comment.txt")"
if [ -n "$EXPECTED" ] && [ "$BUILT" != "$EXPECTED" ]; then
  section_digests "$BUILD/aloop.stored" > "$BUILD/sections.stored"
  section_digests "$DIST/aloop" > "$BUILD/sections.rebuilt"
  echo "build-aloop.sh: sections that differ (stored, rebuilt):" >&2
  diff "$BUILD/sections.stored" "$BUILD/sections.rebuilt" >&2 || true
  echo "build-aloop.sh: the rebuild from the stored profile is $BUILT, not the stored $EXPECTED: this build is not reproducible" >&2
  exit 1
fi
