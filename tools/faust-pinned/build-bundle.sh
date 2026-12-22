#!/bin/sh
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
COMPILE="$ROOT/tools/faust-pinned/compile.sh"
usage() {
  echo "usage: build-bundle.sh generate <class> <source dir|homestack> <dsp file> <faust|faust-scalar> <work dir>" >&2
  echo "       build-bundle.sh compile <class> <work dir> <out dir>" >&2
  echo "       build-bundle.sh all <class> <source dir|homestack> <dsp file> <faust|faust-scalar> <out dir>" >&2
  exit 2
}
stage_sources() {
  mkdir -p "$2"
  if [ "$1" = homestack ]; then
    cp "$ROOT/dsp/loop.dsp" "$ROOT/dsp/aloop.dsp" "$ROOT/dsp/effects_runtime.dsp" "$ROOT"/effects/home/faust/*.dsp "$ROOT"/effects/home/faust/*.h "$2/"
    for lib in "$ROOT"/effects/home/faust/*.lib; do [ ! -e "$lib" ] || cp "$lib" "$2/"; done
    sed -i 's#effects/home/faust/##g' "$2/effects_runtime.dsp"
    sed -i 's#\.\./effects/home/faust/chain\.dsp#chain.dsp#' "$2/aloop.dsp"
  else
    cp -R "$ROOT/$1/." "$2/"
  fi
}
generate() {
  [ $# -eq 5 ] || usage
  CLASS=$1 SOURCE=$2 DSP=$3 CODEGEN=$4
  WORK=$(mkdir -p "$5" && CDPATH='' cd -- "$5" && pwd)
  FAUSTLIB=""
  for dir in /usr/share/faust /usr/local/share/faust; do [ ! -f "$dir/lv2.cpp" ] || FAUSTLIB=$dir; done
  [ -n "$FAUSTLIB" ] || { echo "build-bundle.sh: no faust lv2.cpp architecture file" >&2; exit 1; }
  rm -rf "$WORK/src"
  stage_sources "$SOURCE" "$WORK/src"
  (cd "$WORK/src" && sh "$COMPILE" "$CODEGEN" -t 900 -i -a "$FAUSTLIB/lv2.cpp" -cn "$CLASS" "$DSP" -o "$WORK/$CLASS.cpp")
  echo "build-bundle.sh: $CLASS.cpp from $SOURCE/$DSP ($CODEGEN, $(faust --version | head -n 1))"
}
compile() {
  [ $# -eq 3 ] || usage
  CLASS=$1
  WORK=$(CDPATH='' cd -- "$2" && pwd)
  OUT=$3
  [ -f "$WORK/$CLASS.cpp" ] || { echo "build-bundle.sh: $WORK/$CLASS.cpp is missing: run build-bundle.sh generate first" >&2; exit 1; }
  case $(uname -m) in
    aarch64) ARCH_FLAG=-mcpu=cortex-a53; MACHINE=AArch64 ;;
    x86_64) ARCH_FLAG=-march=x86-64-v2; MACHINE=X86-64 ;;
    *) echo "build-bundle.sh: no LV2 target for $(uname -m)" >&2; exit 2 ;;
  esac
  set -- "-DPLUGIN_URI=\"https://faustlv2.bitbucket.io/$CLASS\"" -DFAUST_META=1 -DFAUST_MIDICC=1 -DFAUST_MTS=1 -DFAUST_UI=0 -DVOICE_CTRLS=1 -DNVOICES=-1 '-DDLLEXT=".so"' -I"$WORK/src"
  BUNDLE="$OUT/$CLASS.lv2"
  rm -rf "$BUNDLE"
  mkdir -p "$BUNDLE"
  sh "$COMPILE" cxx "$@" "$WORK/$CLASS.cpp" -o "$WORK/$CLASS.meta"
  "$WORK/$CLASS.meta" > "$BUNDLE/$CLASS.ttl"
  sh "$COMPILE" cxx -shared "$ARCH_FLAG" "$@" "$WORK/$CLASS.cpp" -o "$BUNDLE/$CLASS.so"
  printf '%s\n' \
    '@prefix doap: <http://usefulinc.com/ns/doap#> .' \
    '@prefix foaf: <http://xmlns.com/foaf/0.1/> .' \
    '@prefix lv2:  <http://lv2plug.in/ns/lv2core#> .' \
    '@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .' \
    '' \
    "<https://faustlv2.bitbucket.io/$CLASS>" \
    '    a lv2:Plugin ;' \
    "    lv2:binary <$CLASS.so> ;" \
    "    rdfs:seeAlso <$CLASS.ttl> ." \
    > "$BUNDLE/manifest.ttl"
  readelf -h "$BUNDLE/$CLASS.so" | grep -q "Machine:.*$MACHINE" || { echo "build-bundle.sh: $CLASS.so is not $MACHINE" >&2; exit 1; }
  nm -D --defined-only "$BUNDLE/$CLASS.so" | grep -q ' lv2_descriptor$' || { echo "build-bundle.sh: $CLASS.so exports no lv2_descriptor" >&2; exit 1; }
  grep -q 'lv2:Plugin' "$BUNDLE/$CLASS.ttl" || { echo "build-bundle.sh: $CLASS.ttl describes no plugin" >&2; exit 1; }
  echo "build-bundle.sh: $BUNDLE ($(wc -c < "$BUNDLE/$CLASS.so") bytes, $MACHINE, $(grep -c 'lv2:port' "$BUNDLE/$CLASS.ttl") port lines)"
}
[ $# -ge 1 ] || usage
PHASE=$1
shift
case $PHASE in
  generate) generate "$@" ;;
  compile) compile "$@" ;;
  all)
    [ $# -eq 5 ] || usage
    generate "$1" "$2" "$3" "$4" "$5/.work-$1"
    compile "$1" "$5/.work-$1" "$5"
    ;;
  *) usage ;;
esac
