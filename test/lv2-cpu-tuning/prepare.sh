#!/bin/sh
set -eu
[ $# -ge 2 ] || { echo "usage: prepare.sh <home|guitar_lofi_fx|pitchtracker|delayverb> <work dir> [extra codegen name=flags ...]" >&2; exit 2; }
BUNDLE=$1
WORK=$(mkdir -p "$2" && cd "$2" && pwd)
shift 2
ROOT=$(pwd)
FAUSTLIB=$(dirname "$(ls -f /usr/share/faust/lv2ui.cpp /usr/local/share/faust/lv2ui.cpp 2>/dev/null | tail -1)")
CURRENT_FLAGS="-vec -fun -dfs -vs 32 -nvi -ct 0"
case $BUNDLE in
  home)
    SRC="$WORK/src"
    mkdir -p "$SRC"
    cp dsp/loop.dsp dsp/aloop.dsp dsp/effects_runtime.dsp "$SRC/"
    cp effects/home/faust/*.dsp effects/home/faust/*.h "$SRC/"
    for lib in effects/home/faust/*.lib; do [ ! -e "$lib" ] || cp "$lib" "$SRC/"; done
    sed -i 's#effects/home/faust/##g' "$SRC/effects_runtime.dsp"
    sed -i 's#\.\./effects/home/faust/chain\.dsp#chain.dsp#' "$SRC/aloop.dsp"
    CLSNAME=aloop
    DSP=aloop.dsp
    LIMIT="-t 900"
    ;;
  guitar_lofi_fx)
    SRC="$ROOT/effects/home/faust"
    CLSNAME=guitar_lofi_fx
    DSP=guitar_lofi_fx.dsp
    LIMIT="-t 900"
    ;;
  pitchtracker)
    SRC="$ROOT/effects/pitchtracker-src"
    CLSNAME=pitchtracker
    DSP=pitchtracker_ac.dsp
    LIMIT="-t 600"
    ;;
  delayverb)
    SRC="$ROOT/effects/delayverb-src"
    CLSNAME=delayverb
    DSP=delayverb.dsp
    LIMIT="-t 900"
    ;;
  *)
    echo "prepare.sh: unknown bundle $BUNDLE" >&2
    exit 2
    ;;
esac
CODEGEN=$(sed -n "/\"class\": \"$CLSNAME\"/,/}/s/.*\"faust\": \"\([a-z-]*\)\".*/\1/p" tools/faust-pinned/bundles.json | head -n 1)
SHIPPED_FLAGS=$(sed -n "s/^$CODEGEN) shift; exec faust \(.*\) \"\$@\";;$/\1/p" tools/faust-pinned/compile.sh)
[ -n "$SHIPPED_FLAGS" ] || { echo "prepare.sh: no faust flags for $BUNDLE in tools/faust-pinned" >&2; exit 1; }
SHIPPED_CPU=$(grep -o -- '-m\(cpu\|tune\)=cortex-a53' tools/faust-pinned/build-bundle.sh | head -n 1)
[ -n "$SHIPPED_CPU" ] || SHIPPED_CPU=none
CPPFLAGS="-DPLUGIN_URI=\"https://faustlv2.bitbucket.io/$CLSNAME\" -DFAUST_META=1 -DFAUST_MIDICC=1 -DFAUST_MTS=1 -DFAUST_UI=0 -DVOICE_CTRLS=1 -DNVOICES=-1"
: > "$WORK/codegens"
generate() {
  name=$1
  flags=$2
  while IFS="$(printf '\t')" read -r earlier earlierFlags; do
    if [ "$earlierFlags" = "$flags" ]; then
      cp "$WORK/$earlier.cpp" "$WORK/$name.cpp"
      printf '%s\t%s\n' "$name" "$flags" >> "$WORK/codegens"
      return 0
    fi
  done < "$WORK/codegens"
  if [ "$flags" = "$CURRENT_FLAGS" ] && [ -n "${FAUST_CACHE:-}" ] && [ -s "$FAUST_CACHE/$CLSNAME.cpp" ]; then
    cp "$FAUST_CACHE/$CLSNAME.cpp" "$WORK/$name.cpp"
  else
    start=$(date +%s.%N)
    (cd "$SRC" && faust $LIMIT -i -a "$FAUSTLIB/lv2.cpp" $flags -cn "$CLSNAME" "$DSP" -o "$WORK/$name.cpp")
    end=$(date +%s.%N)
    echo "faust $flags: $(awk -v a="$start" -v b="$end" 'BEGIN { printf "%.2f", b - a }') s"
  fi
  printf '%s\t%s\n' "$name" "$flags" >> "$WORK/codegens"
}
generate current "$CURRENT_FLAGS"
generate shipped "$SHIPPED_FLAGS"
for extra in "$@"; do
  generate "${extra%%=*}" "${extra#*=}"
done
mkdir -p "$WORK/include"
cp "$SRC"/*.h "$WORK/include/" 2>/dev/null || true
mkdir -p "$WORK/$CLSNAME.lv2"
g++ -std=c++11 -fvisibility=hidden -O3 -DDLLEXT='".so"' $CPPFLAGS -I"$WORK/include" "$WORK/current.cpp" -o "$WORK/$CLSNAME.meta"
"$WORK/$CLSNAME.meta" > "$WORK/$CLSNAME.lv2/$CLSNAME.ttl"
printf '%s\n' "$CLSNAME" > "$WORK/clsname"
printf '%s\n' "$CPPFLAGS" > "$WORK/cppflags"
printf '%s\n' "$SHIPPED_CPU" > "$WORK/shipped-cpu"
python3 tools/efficiency/arm/lv2-ports.py "$WORK/$CLSNAME.lv2/$CLSNAME.ttl" > "$WORK/ports"
cat "$WORK/codegens" "$WORK/shipped-cpu" "$WORK/ports"
