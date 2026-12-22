#!/bin/sh
set -eu
(set -o pipefail) 2>/dev/null && set -o pipefail
KITS=${FACTORY_KITS:-/run/aloop/factory-kits}
CMDLINE=${KERNEL_CMDLINE:-/proc/cmdline}
ATTEMPTS=${FACTORY_KIT_ATTEMPTS:-0}
LONGEST_WAIT_SECONDS=60
PART="$KITS.part"
[ -d "$KITS" ] && exit 0
overlay=$(sed -n 's/.*apkovl=\(http:[^ ]*\)\/[^ /]*.*/\1/p' "$CMDLINE")
[ -n "$overlay" ] || exit 0
mkdir -p "$(dirname "$KITS")"

every_kit_has_kit_json() {
  kits=0
  for kit in "$PART"/factory-kits/*/; do
    [ -s "${kit}kit.json" ] || return 1
    kits=$((kits + 1))
  done
  [ "$kits" -gt 0 ]
}

fetch_once() {
  rm -rf "$PART"
  mkdir "$PART" || return 1
  wget -q -T 20 -O - "$overlay/factory-kits.tar" | tar -x -C "$PART" || return 1
  every_kit_has_kit_json
}

attempt=1
wait_seconds=1
until fetch_once; do
  if [ "$ATTEMPTS" -gt 0 ] && [ "$attempt" -ge "$ATTEMPTS" ]; then
    rm -rf "$PART"
    echo "factory kits: attempt $attempt failed, giving up" >&2
    exit 1
  fi
  echo "factory kits: attempt $attempt failed, next in ${wait_seconds}s" >&2
  sleep "$wait_seconds"
  attempt=$((attempt + 1))
  wait_seconds=$((wait_seconds * 2))
  [ "$wait_seconds" -gt "$LONGEST_WAIT_SECONDS" ] && wait_seconds=$LONGEST_WAIT_SECONDS
done
mv "$PART/factory-kits" "$KITS"
rm -rf "$PART"
