#!/bin/sh
set -eu
bin=${1:?usage: run.sh <surge_lookahead binary>}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
block_bytes=256
stream_bytes=$((64 * 480 * 4))
kept_bytes=$((stream_bytes - block_bytes))

shifted_by_one_block() {
    head -c "$kept_bytes" "$1" > "$dir/lead"
    tail -c +$((block_bytes + 1)) "$2" | head -c "$kept_bytes" > "$dir/lag"
    cmp -s "$dir/lead" "$dir/lag"
}

"$bin" dump 1 "$dir/s1.bin" 0 > /dev/null
"$bin" dump 1 "$dir/s1b.bin" 0 > /dev/null
"$bin" dump 2 "$dir/s2.bin" 0 > /dev/null
"$bin" dump 1 "$dir/r1.bin" -1 > /dev/null
"$bin" dump 1 "$dir/r1b.bin" -1 > /dev/null
"$bin" dump 2 "$dir/r2.bin" -1 > /dev/null

status=0
if cmp -s "$dir/s1.bin" "$dir/s1b.bin"; then control=identical; else control=DIFFER; status=1; fi
if shifted_by_one_block "$dir/s1.bin" "$dir/s2.bin"; then shift=bit-exact; else shift=NOT-bit-exact; status=1; fi
echo "synth-lookahead: send reverb silent (space 0): depth-1 vs depth-1 in separate processes $control; depth-2 == depth-1 delayed one 64-sample block: $shift over 479 blocks"

if cmp -s "$dir/r1.bin" "$dir/r1b.bin"; then rcontrol=identical; else rcontrol=DIFFER; fi
if shifted_by_one_block "$dir/r1.bin" "$dir/r2.bin"; then rshift=bit-exact; else rshift=NOT-bit-exact; fi
echo "synth-lookahead: default space 0.3 (send reverb on): depth-1 vs depth-1 $rcontrol; depth-2 == depth-1 delayed one block: $rshift"

echo "synth-lookahead: added latency 64 samples = 1.333 ms at 48000 Hz"
if ! "$bin"; then status=1; fi
exit "$status"
