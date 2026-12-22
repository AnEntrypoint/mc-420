#!/bin/sh
set -eu
DEST="${1:?usage: fetch-alpine-tools.sh <root dir> <package>...}"
shift
[ "$#" -gt 0 ] || { echo "usage: fetch-alpine-tools.sh <root dir> <package>..." >&2; exit 2; }
ALPINE_BRANCH="${ALPINE_BRANCH:-v3.20}"
ALPINE_IMAGE="${ALPINE_IMAGE:-alpine:3.20}"
ARCH="${ARCH:-aarch64}"
mkdir -p "$DEST"
DEST="$(CDPATH= cd -- "$DEST" && pwd)"
docker run --rm -v "$DEST":/dest -e ARCH="$ARCH" -e BRANCH="$ALPINE_BRANCH" -e OWNER="$(id -u):$(id -g)" "$ALPINE_IMAGE" sh -c '
  set -e
  apk add --no-cache alpine-keys >/dev/null
  apk --root /dest --arch "$ARCH" --initdb --no-scripts --no-cache \
      --keys-dir "/usr/share/apk/keys/$ARCH" \
      -X "https://dl-cdn.alpinelinux.org/alpine/$BRANCH/main" add "$@"
  chown -R "$OWNER" /dest
' fetch-alpine-tools "$@"
echo "[fetch-alpine-tools] $ARCH $ALPINE_BRANCH: $* -> $DEST"
