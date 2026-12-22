#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/playback-pacing-cache
OBSERVES=375000
mkdir -p "$OUT"
g++ -std=c++17 -O3 -DNDEBUG -fno-math-errno -fno-trapping-math -Wall -Wextra -Werror -o "$OUT/bench" test/playback-pacing-cache/bench.cpp
echo "Instructions per AdaptivePlaybackGate::observe over $OBSERVES blocks of 128 frames at 48 kHz, gate 192 to 960, callgrind Ir, $(g++ --version | head -n 1), $(uname -m)"
echo
echo "| stalls per second | before | after |"
echo "|---|---|---|"
for stalls in 0 3.6 40; do
    row="| $stalls"
    for version in before after; do
        profile="$OUT/callgrind.$stalls.$version"
        if ! valgrind --tool=callgrind --toggle-collect=measuredObserves --callgrind-out-file="$profile" "$OUT/bench" "$version" "$OBSERVES" "$stalls" >"$profile.log" 2>&1; then
            cat "$profile.log" >&2
            exit 1
        fi
        total=$(awk '/^(summary|totals):/ { print $2; exit }' "$profile")
        row="$row | $(awk -v t="$total" -v n="$OBSERVES" 'BEGIN { printf "%.1f", t / n }')"
    done
    echo "$row |"
done
