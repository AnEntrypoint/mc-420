set -eu
FLOOD=$1
TAG=$2
OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
date +%s.%N > "$OUT/$TAG.cap_start"
sh "$HERE/capture.sh" "$OUT/$TAG.cap.raw" 110 &
CP=$!
sleep 1
date +%s.%N > "$OUT/$TAG.window_start"
bash "$HERE/window.sh" "$HERE/lost-spike.sh" "$FLOOD" "$TAG" > "$OUT/$TAG.pi.txt" 2>&1 || true
wait "$CP"
sed -n '/^== mon$/,/^== end$/p' "$OUT/$TAG.pi.txt" | sed '1d;$d' | base64 -d > "$OUT/$TAG.mon.gz"
sed -n '/^== tap$/,/^== endtap$/p' "$OUT/$TAG.pi.txt" | sed '1d;$d' | base64 -d | gunzip > "$OUT/$TAG.tap.s32"
node "$HERE/rescale.js" "$OUT/$TAG.cap.raw" "$OUT/$TAG.tap.s32" "$OUT/$TAG.cap.resc.raw" 0
ls -l "$OUT/$TAG".cap.raw "$OUT/$TAG".cap.resc.raw "$OUT/$TAG".mon.gz "$OUT/$TAG".tap.s32 "$OUT/$TAG".pi.txt
