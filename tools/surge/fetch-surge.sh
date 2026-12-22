#!/bin/sh
set -eu
DEST="${1:?usage: fetch-surge.sh <dir>}"
COMMIT=5bc43b6a4abaa4d132c71df3b7ea89b80777a14b
PATCHES="$(cd "$(dirname "$0")" && pwd)/patches"
STAMP="$COMMIT patch4 $(cat "$PATCHES"/*.patch | cksum)"
MODULES="libs/PEGTL libs/eurorack/eurorack libs/fmt libs/luajitlib/cmake libs/oddsound-mts/MTS-ESP libs/pffft libs/r8brain-free-src libs/simde libs/sst/sst-basic-blocks libs/sst/sst-cmake libs/sst/sst-cpputils libs/sst/sst-effects libs/sst/sst-filters libs/sst/sst-plugininfra libs/sst/sst-waveshapers libs/tuning-library libs/zstd"
if [ -f "$DEST/.aloop-surge-commit" ] && [ "$(cat "$DEST/.aloop-surge-commit")" = "$STAMP" ]; then
  echo "surge $COMMIT already at $DEST"
  exit 0
fi
rm -rf "$DEST"
mkdir -p "$DEST"
git -C "$DEST" init -q
git -C "$DEST" remote add origin https://github.com/surge-synthesizer/surge.git
git -C "$DEST" fetch -q --depth 1 origin "$COMMIT"
git -C "$DEST" checkout -q FETCH_HEAD
for m in $MODULES; do
  git -C "$DEST" submodule update --init --depth 1 --recursive "$m" || git -C "$DEST" submodule update --init --recursive "$m"
done
sed -i -e 's#${CMAKE_SOURCE_DIR}/libs/r8brain-free-src#${SURGE_SOURCE_DIR}/libs/r8brain-free-src#g' \
  -e 's#=${CMAKE_PROJECT_VERSION_MAJOR}#=${Surge_VERSION_MAJOR}#' \
  -e 's#=${CMAKE_PROJECT_VERSION_MINOR}#=${Surge_VERSION_MINOR}#' "$DEST/src/common/CMakeLists.txt"
share_table() {
  grep -q "^const static $2;" "$DEST/$1" || { echo "surge patch: '$2' is not defined in $1 as expected"; exit 1; }
  sed -i "s/^const static $2;/inline const $2;/" "$DEST/$1"
}
share_table libs/sst/sst-waveshapers/include/sst/waveshapers/WaveshaperTables.h "WaveshaperTables globalWaveshaperTables"
share_table libs/sst/sst-filters/include/sst/utilities/SincTable.h "SincTable globalSincTable"
for p in "$PATCHES"/*.patch; do
  git -C "$DEST" apply "$p" || { echo "surge patch: $p does not apply"; exit 1; }
done
echo "$STAMP" > "$DEST/.aloop-surge-commit"
echo "surge $COMMIT fetched to $DEST"
