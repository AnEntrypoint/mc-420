#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/dub-gate}
mkdir -p "$OUT"
for header in src/dsp/fx_kernels.h src/dsp/post_stage.h src/dsp/lofi_chain.h; do
  printf '#include "%s"\n' "$header" | g++ -std=c++17 -Wall -Wextra -Werror -fsyntax-only -x c++ -I . - || exit 1
done
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I . -o "$OUT/dub-gate" test/dub-gate/test.cpp || exit 1
"$OUT/dub-gate" > "$OUT/dub-gate.tsv"
status=$?
cat "$OUT/dub-gate.tsv"
exit $status
