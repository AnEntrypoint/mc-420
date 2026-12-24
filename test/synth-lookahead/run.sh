#!/bin/sh
set -eu
bin=${1:?usage: run.sh <surge_lookahead binary>}
dir=$(cd "$(dirname "$bin")" && pwd)/synth-lookahead-dumps
mkdir -p "$dir"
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

largest_difference() {
    python3 -I -c 'import struct, sys
a = open(sys.argv[1], "rb").read()
b = open(sys.argv[2], "rb").read()[:len(a)]
n = len(b) // 4
x = struct.unpack("<%df" % n, a[:4 * n])
y = struct.unpack("<%df" % n, b[:4 * n])
print("%.3g" % max(abs(p - q) for p, q in zip(x, y)))' "$1" "$2"
}

report() {
    label=$1
    lead=$2
    lag=$3
    blocks=$4
    allowed=${5:-}
    if shifted_by_blocks "$dir/$lead" "$dir/$lag" "$blocks"; then
        echo "synth-lookahead: $label: shifted by $blocks block(s) is bit-exact over the stream"
    elif [ -n "$allowed" ] && largest=$(largest_difference "$dir/lead" "$dir/lag") && awk -v d="$largest" -v a="$allowed" 'BEGIN { exit !(d <= a) }'; then
        echo "synth-lookahead: $label: shifted by $blocks block(s) differs by at most $largest (allowed $allowed, about -90 dBFS)"
    else
        first=$(cmp "$dir/lead" "$dir/lag" 2>/dev/null | sed -n 's/.*byte \([0-9]*\).*/\1/p')
        echo "synth-lookahead: $label: NOT bit-exact at $blocks block(s) shift, first difference in block $(( (${first:-1} - 1) / block_bytes ))"
        status=1
    fi
}

"$bin" dump 0 "$dir/s0.bin" 0 > /dev/null
"$bin" dump 1 "$dir/s1.bin" 0 > /dev/null
"$bin" dump 1 "$dir/s1b.bin" 0 > /dev/null
"$bin" dump 2 "$dir/s2.bin" 0 > /dev/null
"$bin" dump 3 "$dir/s3.bin" 0 > /dev/null
"$bin" dump 0 "$dir/r0.bin" -1 > /dev/null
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
report "send reverb silent, inline against depth 1" s0.bin s1.bin 1 3.2e-5
report "send reverb silent, inline against depth 3" s0.bin s3.bin 3 3.2e-5

if cmp -s "$dir/r1.bin" "$dir/r1b.bin"; then
    echo "synth-lookahead: default space 0.3: depth-1 control in a separate process identical"
else
    echo "synth-lookahead: default space 0.3: depth-1 control DIFFERS"
    status=1
fi
report "default space 0.3, depth 2" r1.bin r2.bin 1
report "default space 0.3, depth 3" r1.bin r3.bin 2
report "default space 0.3, inline against depth 1" r0.bin r1.bin 1
report "default space 0.3, inline against depth 3" r0.bin r3.bin 3

echo "synth-lookahead: latency against inline: depth 1 = 1 block = 1.333 ms, depth 2 = 2.667 ms, depth 3 = 3 blocks = 192 samples = 4.000 ms at 48000 Hz"
for check in timed timed-inline keybed room fallback decide; do
    if ! "$bin" "$check"; then status=1; fi
done
if [ "${SYNTH_LOOKAHEAD_PACED:-1}" = 1 ]; then
    if ! "$bin"; then status=1; fi
fi
exit "$status"
