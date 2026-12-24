#!/bin/sh
set -u
repo=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
nights=${NIGHTS_DIR:-/data/workspace/tmp/mc-420/night}
served=${NETBOOT_URL:-http://192.168.137.1:8080/}
export PATH=${NIGHT_PATH:-/data/cache/venvs/ml/bin:/data/cache/node/current/bin:/usr/bin:/bin}
cd "$repo" || exit 1
mkdir -p "$nights"
restarts=board
if ! curl -sf -m 5 -o /dev/null "$served" || ! pgrep -x dnsmasq > /dev/null; then
  restarts=aloop
  echo "the netboot server is not running: no step restarts the board"
fi
out=$nights/$(date -u +%Y-%m-%dT%H%M)
node tools/pi-window/night.cjs --out="$out" --restarts=$restarts
code=$?
lines=$(find "$out" -maxdepth 1 -name 'night-*.jsonl' | head -n 1)
[ -n "$lines" ] || { echo "no lines were written (exit $code): nothing to commit"; exit "$code"; }
index=$(mktemp -u)
name=docs/proofs/lab/$(basename "$lines")
git fetch -q origin main &&
  GIT_INDEX_FILE=$index git read-tree origin/main &&
  GIT_INDEX_FILE=$index git update-index --add --cacheinfo "100644,$(git hash-object -w "$lines"),$name" &&
  commit=$(git commit-tree "$(GIT_INDEX_FILE=$index git write-tree)" -p origin/main -m "The lab MC-420 played the night: $(basename "$lines" .jsonl)") &&
  git push -q origin "$commit:refs/heads/main" &&
  echo "pushed $name as $commit" || echo "NOT PUSHED: $lines"
rm -f "$index"
exit "$code"
