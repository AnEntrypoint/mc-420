#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
[ "$#" -ge 1 ] || { echo "usage: $0 <new directory> [--helpers=<dir with power-sampler and pmu-blocks>]" >&2; exit 2; }
out=$1
shift
exec node "$here/bench.cjs" --run --only=load-heat --lock=held --idle=5 --out="$out" "$@"
