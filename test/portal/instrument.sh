#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: test/portal/instrument.sh <aarch64 aloop> <scratch dir>" >&2; exit 2; }
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
ALOOP="$(CDPATH= cd -- "$(dirname -- "$1")" && pwd)/$(basename "$1")"
mkdir -p "$2/root/run" "$2/root/media/aloop-portal" "$2/root/etc"
ROOT_DIR="$(CDPATH= cd -- "$2/root" && pwd)"
sh "$REPO/portal/build.sh" "$ROOT_DIR/aloop-portal" -static -s
node "$REPO/web/build.mjs" "$ROOT_DIR/web" > /dev/null
cp "$ALOOP" "$ROOT_DIR/aloop"
chmod 755 "$ROOT_DIR/aloop"
cp "$REPO/config/aloop.conf" "$ROOT_DIR/etc/aloop.conf"
echo usb > "$ROOT_DIR/media/audio-setup.txt"
TOKEN=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
printf 'aa11\t%s\tTest\n' "$TOKEN" > "$ROOT_DIR/media/aloop-portal/access.conf"
NAME="mc420-portal-$$"
trap 'docker rm -f "$NAME" > /dev/null 2>&1 || true' EXIT
docker run -d --name "$NAME" --network host --ulimit rtprio=95:95 --ulimit memlock=-1:-1 --cap-add SYS_NICE --cap-add IPC_LOCK \
  -v "$ROOT_DIR":/portal -v "$ROOT_DIR/run":/run/aloop -v "$REPO/vendor/lib-aarch64":/vendor:ro -v "$REPO/vendor/share-alsa":/usr/share/alsa:ro -v "$REPO/config/controls.conf":/etc/aloop-controls.conf:ro alpine:3.20 sh -c '
    LD_LIBRARY_PATH=/vendor /portal/aloop --config /portal/etc/aloop.conf > /portal/aloop.log 2>&1 &
    exec /portal/aloop-portal --port 18420 --etc /portal/etc --run /run/aloop --web /portal/web --media /portal/media > /portal/portal.log 2>&1' > /dev/null
_waited=0
while [ ! -S "$ROOT_DIR/run/portal.sock" ] && [ "$_waited" -lt 60 ]; do sleep 0.5; _waited=$((_waited + 1)); done
RESULT=0
node "$REPO/test/portal/instrument.mjs" 18420 "$TOKEN" || RESULT=$?
if [ "$RESULT" -ne 0 ]; then for _log in "$ROOT_DIR/aloop.log" "$ROOT_DIR/portal.log"; do echo "== $_log"; tail -n 40 "$_log"; done; fi
exit "$RESULT"
