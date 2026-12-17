#!/bin/sh
set -eu
bin=${1:?usage: run.sh <surge_lookahead binary>}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
block_bytes=256
stream_bytes=$((64 * 480 * 4))
status=0

shifted_by_blocks() {
    lag_bytes=$(($3 * block_bytes))
    kept_bytes=$((stream_bytes - lag_bytes))
    head -c "$kept_bytes" "$1" > "$dir/lead"
    tail -c +$((lag_bytes + 1)) "$2" | head -c "$kept_bytes" > "$dir/lag"
    cmp -s "$dir/lead" "$dir/lag"
}

report() {
    label=$1
    lead=$2
    lag=$3
    blocks=$4
    if shifted_by_blocks "$dir/$lead" "$dir/$lag" "$blocks"; then
        echo "synth-lookahead: $label: depth shifted by $blocks block(s) is bit-exact over the stream"
    else
        echo "synth-lookahead: $label: NOT bit-exact at $blocks block(s) shift"
        status=1
    fi
}

"$bin" dump 1 "$dir/s1.bin" 0 > /dev/null
"$bin" dump 1 "$dir/s1b.bin" 0 > /dev/null
"$bin" dump 2 "$dir/s2.bin" 0 > /dev/null
"$bin" dump 3 "$dir/s3.bin" 0 > /dev/null
"$bin" dump 1 "$dir/r1.bin" -1 > /dev/null
"$bin" dump 1 "$dir/r1b.bin" -1 > /dev/null
"$bin" dump 2 "$dir/r2.bin" -1 > /dev/null
"$bin" dump 3 "$dir/r3.bin" -1 > /dev/null

if cmp -s "$dir/s1.bin" "$dir/s1b.bin"; then
    echo "synth-lookahead: send reverb silent: depth-1 control in a separate process identical"
else
    echo "synth-lookahead: send reverb silent: depth-1 control DIFFERS"
    status=1
fi
report "send reverb silent, depth 2" s1.bin s2.bin 1
report "send reverb silent, depth 3" s1.bin s3.bin 2

if cmp -s "$dir/r1.bin" "$dir/r1b.bin"; then
    echo "synth-lookahead: default space 0.3: depth-1 control in a separate process identical"
else
    echo "synth-lookahead: default space 0.3: depth-1 control DIFFERS"
    status=1
fi
report "default space 0.3, depth 2" r1.bin r2.bin 1
report "default space 0.3, depth 3" r1.bin r3.bin 2

echo "synth-lookahead: added latency depth 3 = 2 blocks = 128 samples = 2.667 ms at 48000 Hz (depth 2 = 1.333 ms)"
if ! "$bin"; then status=1; fi
exit "$status"
