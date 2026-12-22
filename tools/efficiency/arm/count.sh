#!/bin/sh
set -eu
[ $# -ge 3 ] || { echo "usage: count.sh <qemu-aarch64> <sysroot> <profile-out> <program> [args ...]"; exit 2; }
QEMU=$1; SYS=$2; OUT=$3; shift 3
PIPE=$(mktemp -u)
mkfifo "$PIPE"
trap 'rm -f "$PIPE"' EXIT
awk -F/ '/^Trace/ { n++; at[$2]++ } END { printf "instructions %d\n", n; for (a in at) print a, at[a] > OUT }' OUT="$OUT" "$PIPE" &
"$QEMU" -one-insn-per-tb -d exec,nochain -D "$PIPE" -L "$SYS" "$@"
wait
