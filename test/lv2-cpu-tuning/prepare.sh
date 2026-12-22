#!/bin/sh
set -eu
[ $# -ge 2 ] || { echo "usage: prepare.sh <home|guitar_lofi_fx|pitchtracker|delayverb> <work dir>" >&2; exit 2; }
BUNDLE=$1
WORK=$(mkdir -p "$2" && cd "$2" && pwd)
ROOT=$(pwd)
FAUSTLIB=$(dirname "$(ls -f /usr/share/faust/lv2ui.cpp /usr/local/share/faust/lv2ui.cpp 2>/dev/null | tail -1)")
FLAGS="-vec -fun -dfs -vs 32 -nvi -ct 0"
case $BUNDLE in
  home)
    SRC="$WORK/src"
    mkdir -p "$SRC"
    cp dsp/loop.dsp dsp/aloop.dsp dsp/effects_runtime.dsp "$SRC/"
    cp effects/home/faust/*.dsp effects/home/faust/*.h "$SRC/"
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
CPPFLAGS="-DPLUGIN_URI=\"https://faustlv2.bitbucket.io/$CLSNAME\" -DFAUST_META=1 -DFAUST_MIDICC=1 -DFAUST_MTS=1 -DFAUST_UI=0 -DVOICE_CTRLS=1 -DNVOICES=-1"
CACHED=${FAUST_CACHE:-}
if [ -n "$CACHED" ] && [ -s "$CACHED/$CLSNAME.cpp" ]; then
  cp "$CACHED/$CLSNAME.cpp" "$WORK/$CLSNAME.cpp"
else
  (cd "$SRC" && faust $LIMIT -i -a "$FAUSTLIB/lv2.cpp" $FLAGS -cn "$CLSNAME" "$DSP" -o "$WORK/$CLSNAME.cpp")
fi
mkdir -p "$WORK/include"
cp "$SRC"/*.h "$WORK/include/" 2>/dev/null || true
mkdir -p "$WORK/$CLSNAME.lv2"
g++ -std=c++11 -fvisibility=hidden -O3 -DDLLEXT='".so"' $CPPFLAGS -I"$WORK/include" "$WORK/$CLSNAME.cpp" -o "$WORK/$CLSNAME.meta"
"$WORK/$CLSNAME.meta" > "$WORK/$CLSNAME.lv2/$CLSNAME.ttl"
printf '%s\n' "$CLSNAME" > "$WORK/clsname"
printf '%s\n' "$CPPFLAGS" > "$WORK/cppflags"
python3 tools/efficiency/arm/lv2-ports.py "$WORK/$CLSNAME.lv2/$CLSNAME.ttl" > "$WORK/ports"
cat "$WORK/ports"
