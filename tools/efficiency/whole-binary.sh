#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH='' cd -- "$HERE/../.." && pwd)
[ $# -ge 2 ] || { echo "usage: tools/efficiency/whole-binary.sh <aloop> <out dir> [virtual seconds]" >&2; exit 2; }
REAL=$(CDPATH='' cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
OUT=$2
SECS=${3:-20}
rm -rf "$OUT"
mkdir -p "$OUT/bin"
OUT=$(CDPATH='' cd -- "$OUT" && pwd)
cat > "$OUT/bin/aloop" <<EOF
#!/bin/sh
exec valgrind --tool=callgrind --separate-threads=yes --callgrind-out-file=$OUT/callgrind.%p $REAL "\$@"
EOF
chmod 755 "$REAL" "$OUT/bin/aloop"
KO_ALOOP_PROCESS=".*valgrind .*$REAL" KO_VIRTUAL=1 KO_WALL_SECONDS=${KO_WALL_SECONDS:-1500} KO_VIRTUAL_RUNNING_GRACE_MS=600000 KO_VIRTUAL_BLOCKED_GRACE_MS=2000 KO_PLAY=1 \
  sh "$REPO/tools/ko-sync/jam.sh" "$OUT/bin/aloop" "$OUT/jam" "$SECS" 1 > "$OUT/jam.txt" 2>&1 || true
python3 "$HERE/whole_binary.py" "$OUT"
