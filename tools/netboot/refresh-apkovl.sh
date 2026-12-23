#!/bin/bash
set -euo pipefail
SERVED_DIR=${SERVED_DIR:-/srv/tftp/aloop-netboot}
ARCHIVE="$SERVED_DIR/aloop.apkovl.tar.gz"
REPO=${REPO:-AnEntrypoint/mc-420}
WITNESSED=${NETBOOT_WITNESSED:-$(cd "$(dirname "$0")" && pwd)/witnessed-builds.tsv}
PIN=${NETBOOT_PIN:-$(awk -F'\t' '$1 ~ /^[0-9a-f]+$/ && length($1) == 40 { commit = $1 } END { print commit }' "$WITNESSED")}
LV2_SOURCE=${NETBOOT_LV2_DIR:-}
BINARY=${1:-}
if [ $# -ge 2 ]; then LV2_SOURCE=$2; fi
[ -f "$ARCHIVE" ] || { echo "served payload not found: $ARCHIVE" >&2; exit 2; }
[ -z "$BINARY" ] || [ -f "$BINARY" ] || { echo "binary not found: $BINARY" >&2; exit 2; }
if [ -z "$PIN" ] && { [ -z "$BINARY" ] || [ -z "$LV2_SOURCE" ]; }; then
  echo "no build has passed a hardware witness yet ($WITNESSED names none), so there is no default to serve; the served payload is unchanged" >&2
  echo "name a green pipeline commit with NETBOOT_PIN=<commit>, or pass <binary> <lv2 dir>" >&2
  exit 7
fi
WORK=$(mktemp -d "$SERVED_DIR/.refresh-apkovl.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

BINARY_COMMIT=""
PIPELINE_RUN=""
pipeline_run() {
  if [ -z "$PIPELINE_RUN" ]; then
    PIPELINE_RUN=$(gh api "/repos/$REPO/actions/workflows/pipeline.yml/runs?head_sha=$PIN&status=success&per_page=1" \
      -q '.workflow_runs[0].id // empty')
    [ -n "$PIPELINE_RUN" ] || { echo "no green pipeline run for pin $PIN" >&2; exit 4; }
  fi
}
fetch_artifact() {
  RUN=$1
  NAME=$2
  DEST=$3
  AID=$(gh api "/repos/$REPO/actions/runs/$RUN/artifacts" \
    -q "first(.artifacts[] | select(.expired == false and .name==\"$NAME\") | .id) // empty")
  [ -n "$AID" ] || { echo "artifact $NAME is missing on run $RUN or has expired: rerun that pipeline, or pass <binary> <lv2 dir>" >&2; exit 5; }
  mkdir -p "$DEST"
  gh api "/repos/$REPO/actions/artifacts/$AID/zip" > "$WORK/$NAME.zip"
  python3 -I -c '
import sys, zipfile
archive = zipfile.ZipFile(sys.argv[1])
dest = sys.argv[2]
for name in archive.namelist():
    if name.startswith("/") or ".." in name.split("/"):
        continue
    archive.extract(name, dest)
' "$WORK/$NAME.zip" "$DEST"
}

if [ -n "$BINARY" ]; then
  echo "using binary $BINARY (pin ${PIN:-none})"
else
  pipeline_run
  fetch_artifact "$PIPELINE_RUN" aloop-aarch64-musl "$WORK/artifacts/bin"
  BINARY="$WORK/artifacts/bin/aloop"
  BINARY_COMMIT=$PIN
  [ -f "$BINARY" ] || { echo "aloop binary missing in pipeline run $PIPELINE_RUN" >&2; exit 5; }
  echo "fetched aloop from pipeline run $PIPELINE_RUN (pin $PIN)"
fi

mkdir -p "$WORK/ovl"
tar -xzf "$ARCHIVE" -C "$WORK/ovl"
find "$WORK/ovl/effects" -mindepth 1 -maxdepth 1 ! -name home ! -name user ! -name delayverb -printf './effects/%f/\n' > "$WORK/dirs.dropped"
find "$WORK/ovl/effects" -mindepth 1 -maxdepth 1 ! -name home ! -name user ! -name delayverb -exec rm -rf {} +
mkdir -p "$WORK/ovl/effects/home" \
         "$WORK/ovl/effects/delayverb" \
         "$WORK/ovl/opt/aloop" "$WORK/ovl/etc/init.d"

STAGED=0
install -m 755 "$(cd "$(dirname "$0")" && pwd)/etc/init.d/aloop" "$WORK/ovl/etc/init.d/aloop"
stage_bundles() {
  for bundle in "$1"/*.lv2; do
    if [ ! -d "$bundle" ]; then continue; fi
    name=$(basename "$bundle")
    case "$name" in
      aloop.lv2) continue ;;
      pitchtracker.lv2) continue ;;
      delayverb.lv2) dest="$WORK/ovl/effects/delayverb" ;;
      *) dest="$WORK/ovl/effects/home" ;;
    esac
    rm -rf "${dest:?}/${name:?}"
    cp -a "$bundle" "$dest/"
    STAGED=$((STAGED+1))
  done
}

for dir in home delayverb; do
  for old in "$WORK/ovl/effects/$dir"/*.lv2; do
    if [ -d "$old" ]; then rm -rf "$old"; fi
  done
done

if [ -n "$LV2_SOURCE" ]; then
  [ -d "$LV2_SOURCE" ] || { echo "LV2 source dir not found: $LV2_SOURCE" >&2; exit 2; }
  stage_bundles "$LV2_SOURCE"
  echo "staged LV2 bundles from $LV2_SOURCE"
else
  pipeline_run
  for name in guitar-lofi-fx-lv2 delayverb-lv2; do
    dest="$WORK/artifacts/$name"
    fetch_artifact "$PIPELINE_RUN" "$name" "$dest"
    stage_bundles "$dest"
  done
  echo "fetched LV2 bundles from pipeline run $PIPELINE_RUN (pin $PIN)"
fi
[ "$STAGED" -gt 0 ] || { echo "no LV2 bundles staged for pin $PIN" >&2; exit 6; }

install -m 755 "$BINARY" "$WORK/ovl/opt/aloop/aloop"
rm -f "$WORK/ovl/opt/aloop/aloop.build"
[ ! -f "$BINARY.build" ] || install -m 644 "$BINARY.build" "$WORK/ovl/opt/aloop/aloop.build"
NEW="$WORK/aloop.apkovl.tar.gz"
(cd "$WORK/ovl" && tar --numeric-owner -czf "$NEW" .)
tar -tzf "$ARCHIVE" > "$WORK/entries.before"
tar -tzf "$NEW" > "$WORK/entries.after"
grep -v '\.lv2' "$WORK/entries.before" > "$WORK/entries.keep" || true
if [ -s "$WORK/dirs.dropped" ]; then grep -v -F -f "$WORK/dirs.dropped" "$WORK/entries.keep" > "$WORK/entries.keep.next" || true; mv "$WORK/entries.keep.next" "$WORK/entries.keep"; fi
sort -o "$WORK/entries.keep" "$WORK/entries.keep"
sort -o "$WORK/entries.after" "$WORK/entries.after"
comm -23 "$WORK/entries.keep" "$WORK/entries.after" > "$WORK/entries.missing"
[ ! -s "$WORK/entries.missing" ] || { echo "payload lost non-LV2 entries; refusing to install" >&2; cat "$WORK/entries.missing" >&2; exit 2; }

NEW_SHA=$(tar -xzOf "$NEW" ./opt/aloop/aloop | sha256sum | cut -c1-64)
WANT_SHA=$(sha256sum "$BINARY" | cut -c1-64)
[ "$NEW_SHA" = "$WANT_SHA" ] || { echo "binary sha mismatch in archive" >&2; exit 3; }

LV2_CHECKED=0
TTL_CHECKED=0
SO_CHECKED=0
while IFS= read -r rel; do
  [ -n "$rel" ] || continue
  got=$(tar -xzOf "$NEW" "./$rel" | sha256sum | cut -c1-64)
  want=$(sha256sum "$WORK/ovl/$rel" | cut -c1-64)
  [ "$got" = "$want" ] || { echo "LV2 sha mismatch in archive: $rel" >&2; exit 3; }
  LV2_CHECKED=$((LV2_CHECKED+1))
  case "$rel" in
    *.ttl) TTL_CHECKED=$((TTL_CHECKED+1)) ;;
    *.so) SO_CHECKED=$((SO_CHECKED+1)) ;;
  esac
done <<EOF
$(cd "$WORK/ovl" && find effects -type f \( -name '*.ttl' -o -name '*.so' \) -print | sort)
EOF
[ "$TTL_CHECKED" -gt 0 ] && [ "$SO_CHECKED" -gt 0 ] || { echo "rebuilt payload has no LV2 ttl/so entries" >&2; exit 3; }

STAMP=$(date -u +%Y%m%dT%H%M%SZ)
BACKUP="$ARCHIVE.bak-$STAMP"
cp -p "$ARCHIVE" "$BACKUP"
chmod 644 "$NEW"
rm -f "$SERVED_DIR/aloop.served"
mv -f "$NEW" "$ARCHIVE"
[ -z "$BINARY_COMMIT" ] || printf '{"commit":"%s"}\n' "$BINARY_COMMIT" > "$SERVED_DIR/aloop.served"
printf 'NETBOOT_PIN=%s\nBINARY_SHA256=%s\nLV2_BUNDLES=%s\n' "$PIN" "$WANT_SHA" "$STAGED" > "$WORK/aloop.apkovl.pin"
chmod 644 "$WORK/aloop.apkovl.pin"
mv -f "$WORK/aloop.apkovl.pin" "$ARCHIVE.pin"
echo "installed apkovl with aloop sha256 $WANT_SHA, $STAGED LV2 bundles, $LV2_CHECKED ttl/so verified (backup $BACKUP)"
