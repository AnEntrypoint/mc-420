#!/bin/bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:?usage: build-device.sh <out dir> [deps dir]}
DEPS=${2:-$OUT/../host-build-deps}
mkdir -p "$DEPS/debs" "$OUT"
DEPS=$(cd "$DEPS" && pwd)
OUT=$(cd "$OUT" && pwd)
LIBDIR=$DEPS/root/usr/lib/$(gcc -print-multiarch)
PKG_CONFIG=$DEPS/pkg-config
if pkg-config --exists alsa 2> /dev/null; then
  PKG_CONFIG=$(command -v pkg-config)
elif [ ! -x "$PKG_CONFIG" ]; then
  APT="-o Dir::State::lists=$DEPS/apt/lists -o Dir::Cache=$DEPS/apt/cache -o Debug::NoLocking=1"
  mkdir -p "$DEPS/apt/lists/partial" "$DEPS/apt/cache/archives/partial"
  apt-get $APT update > /dev/null
  (cd "$DEPS/debs" && apt-get $APT download libasound2-dev pkgconf-bin libpkgconf7)
  for deb in "$DEPS"/debs/*.deb; do dpkg -x "$deb" "$DEPS/root"; done
  sed -i "s#^prefix=.*#prefix=$DEPS/root/usr#" "$LIBDIR/pkgconfig/alsa.pc"
  ln -sf "$(ldconfig -p | awk '/libasound\.so\.2 /{print $NF; exit}')" "$LIBDIR/libasound.so"
  printf '#!/bin/sh\nexport LD_LIBRARY_PATH=%s\nexport PKG_CONFIG_PATH=%s\nexec %s "$@"\n' "$LIBDIR" "$LIBDIR/pkgconfig" "$DEPS/root/usr/bin/pkgconf" > "$DEPS/pkg-config"
  chmod +x "$DEPS/pkg-config"
fi
export LIBRARY_PATH=$LIBDIR
cd "$ROOT"
configure() {
  cmake -S src -B "$OUT" -G Ninja -DCMAKE_BUILD_TYPE="${ALOOP_BUILD_TYPE:-Release}" -DALOOP_MCPU="${ALOOP_MCPU:-}" -DALOOP_ARM_TUNE="${ALOOP_ARM_TUNE-cortex-a53}" -DALOOP_LTO="${ALOOP_LTO:-ON}" -DALOOP_PGO="$1" -DALOOP_PGO_PROFILE="${ALOOP_PGO_PROFILE:-}" -DALOOP_SURGE_SOURCE="${ALOOP_SURGE_SOURCE:-}" -DPKG_CONFIG_EXECUTABLE="$PKG_CONFIG" -DFETCHCONTENT_BASE_DIR="$DEPS/fetchcontent" > "$OUT/configure.log" || { tail -20 "$OUT/configure.log"; exit 1; }
}
build() {
  cmake --build "$OUT" -j"${ALOOP_JOBS:-2}" -- -k 0 > "$OUT/build.log" || { grep -m20 -E "error|Error" "$OUT/build.log"; exit 1; }
}
if [ "${ALOOP_PGO:-}" = train ]; then
  configure generate
  build
  cmake --build "$OUT" --target aloop_pgo_train > "$OUT/pgo-train.log" 2>&1 || { tail -20 "$OUT/pgo-train.log"; exit 1; }
  configure use
  build
else
  configure "${ALOOP_PGO:-}"
  build
fi
nm -C --defined-only "$OUT/aloop" | awk '$2 ~ /^[TtWw]$/ { $1 = ""; print }' | grep "aloop::" | sort -u > "$OUT/symbols.txt"
echo "built $OUT/aloop ($(wc -l < "$OUT/symbols.txt") aloop:: symbols)"
