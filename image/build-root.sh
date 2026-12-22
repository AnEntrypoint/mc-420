#!/bin/sh
set -eu
USAGE="usage: build-root.sh <boot tree with apks/ and aloop.apkovl.tar.gz> <out squashfs>"
BOOT_TREE="${1:?$USAGE}"
OUT="${2:?$USAGE}"
ALPINE_IMAGE="${ALPINE_IMAGE:-alpine:3.20}"
fail() { echo "[root] $*" >&2; exit 1; }

BOOT_TREE="$(CDPATH= cd -- "$BOOT_TREE" && pwd)"
[ -f "$BOOT_TREE/aloop.apkovl.tar.gz" ] || fail "$BOOT_TREE has no aloop.apkovl.tar.gz"
[ -d "$BOOT_TREE/apks" ] || fail "$BOOT_TREE has no apks/ repository"
OUT_DIR="$(CDPATH= cd -- "$(dirname -- "$OUT")" && pwd)"
OUT_NAME="$(basename -- "$OUT")"
command -v docker >/dev/null 2>&1 || fail "docker is needed to run Alpine's aarch64 apk (CI only)"

docker run --rm --privileged --platform linux/arm64 \
  -v "$BOOT_TREE":/boot-tree:ro -v "$OUT_DIR":/out \
  -e OUT_NAME="$OUT_NAME" -e OWNER="$(id -u):$(id -g)" \
  "$ALPINE_IMAGE" sh -euc '
    apk add --no-cache squashfs-tools >/dev/null
    R=/rootfs
    mkdir -p "$R/etc/apk/keys"
    cp -a /etc/apk/keys/. "$R/etc/apk/keys/"
    apk add --root "$R" --initdb --quiet --no-network --repositories-file /dev/null
    tar -C "$R" -zxvf /boot-tree/aloop.apkovl.tar.gz > /tmp/ovlfiles
    [ ! -d "$R/root" ] || chmod 700 "$R/root"
    mkdir -p "$R/sys" "$R/proc" "$R/dev"
    mount -o bind /sys "$R/sys"
    mount -o bind /proc "$R/proc"
    mount -o bind /dev "$R/dev"
    modloop_verifier=
    for initramfs in $(find /boot-tree -name "initramfs-*" -type f); do
      if gzip -dc "$initramfs" 2>/dev/null | cpio -t 2>/dev/null | grep -q "var/cache/misc/.*modloop.*SIGN.RSA.*pub"; then modloop_verifier=openssl; fi
    done
    apk add --root "$R" --repositories-file /dev/null --repository /boot-tree/apks --no-network --initramfs-diskless-boot \
      --clean-protected --overlay-from-stdin alpine-base $modloop_verifier $(cat "$R/etc/apk/world") < /tmp/ovlfiles
    umount "$R/sys" "$R/proc" "$R/dev"
    mkdir -p "$R/usr/share/aloop"
    sha256sum /boot-tree/aloop.apkovl.tar.gz | cut -d" " -f1 > "$R/usr/share/aloop/root-apkovl.sha256"
    awk -F: "/^P:/ { print \$2 }" "$R/lib/apk/db/installed" | sort > "$R/usr/share/aloop/root-packages"
    rm -rf "$R/var/cache/apk"/* "$R/tmp"/*
    mksquashfs "$R" "/out/$OUT_NAME" -comp zstd -Xcompression-level 19 -noappend -no-xattrs -quiet
    chown "$OWNER" "/out/$OUT_NAME"
    echo "[root] $(wc -l < "$R/usr/share/aloop/root-packages") packages and the overlay in $OUT_NAME ($(du -sh "/out/$OUT_NAME" | cut -f1), $(du -sh "$R" | cut -f1) unpacked)"
  '
