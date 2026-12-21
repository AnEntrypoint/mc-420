#!/bin/sh
set -u
BOARD="${1:?usage: tools/netboot/fetch-ci-root.sh <board> <out-dir>}"
OUT="${2:?usage: tools/netboot/fetch-ci-root.sh <board> <out-dir>}"
REPO=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
NAME="aloop-$BOARD-netboot-root"
cd "$REPO" || exit 2
URL=$(gh api "repos/{owner}/{repo}/actions/artifacts?name=$NAME&per_page=20" \
        --jq '[.artifacts[] | select(.expired == false)][0].archive_download_url // empty')
[ -n "$URL" ] || { echo "no unexpired $NAME artifact"; echo "FETCH_DONE 2"; exit 2; }
mkdir -p "$OUT"
cd "$OUT" || exit 2
HDR="$OUT/.auth-header"
trap 'rm -f "$HDR"' EXIT INT TERM
( umask 077 && printf 'Authorization: Bearer %s\n' "$(gh auth token)" > "$HDR" )
n=0
while [ "$n" -lt 60 ]; do
  curl -sS -L -C - --connect-timeout 90 --speed-limit 1 --speed-time 180 -H @"$HDR" -o art.zip "$URL" \
    && python3 -c "import zipfile,sys; sys.exit(zipfile.ZipFile('art.zip').testzip() is not None)" 2>/dev/null && break
  n=$((n + 1))
  echo "attempt $n: $(stat -c %s art.zip 2>/dev/null || echo 0) bytes so far"
  sleep 10
done
rm -f "$HDR"
python3 -c "import zipfile; zipfile.ZipFile('art.zip').extractall('.')" || { echo "FETCH_DONE 1"; exit 1; }
rm -rf "aloop-netboot-$BOARD"
tar -xzf "aloop-netboot-$BOARD.tar.gz" || { echo "FETCH_DONE 1"; exit 1; }
BOARD="$BOARD" sh "$REPO/image/validate-netboot.sh" "$OUT/aloop-netboot-$BOARD"
rc=$?
echo "FETCH_DONE $rc"
exit "$rc"
