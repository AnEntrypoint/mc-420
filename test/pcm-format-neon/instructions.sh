#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/pcm-format-neon
BLOCKS=1000
mkdir -p "$OUT"
g++ -std=c++17 -O3 -DNDEBUG -fno-math-errno -fno-trapping-math -Wall -Wextra -Werror -o "$OUT/bench" test/pcm-format-neon/bench.cpp
echo "Instructions per 128-frame stereo block (256 samples), callgrind Ir inside one call of the conversion compiled on its own for a format known only at run time, $(g++ --version | head -n 1), $(uname -m)"
echo
echo "| format | direction | before | after |"
echo "|---|---|---|---|"
for format in S32 S24In32 S24Packed S16 Float32; do
    for direction in read write; do
        row="| $format | $direction"
        for version in before after; do
            profile="$OUT/callgrind.$format.$direction.$version"
            if ! valgrind --tool=callgrind --toggle-collect=measuredBlocks --callgrind-out-file="$profile" "$OUT/bench" "$format" "$direction" "$version" "$BLOCKS" >"$profile.log" 2>&1; then
                cat "$profile.log" >&2
                exit 1
            fi
            total=$(awk '/^(summary|totals):/ { print $2; exit }' "$profile")
            row="$row | $((total / BLOCKS))"
        done
        echo "$row |"
    done
done
echo
echo "Disassembly of the conversions after:" >&2
objdump -d --no-show-raw-insn "$OUT/bench" | awk '/^[0-9a-f]+ <(readAfter|writeAfter|_ZN5aloop[^>]*)>:/ { show = 1 } /^$/ { show = 0 } show' >&2
