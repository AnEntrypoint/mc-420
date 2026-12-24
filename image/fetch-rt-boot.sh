#!/bin/sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
fail() { echo "[rt-boot] $*" >&2; exit 1; }
usage() {
  echo "usage: fetch-rt-boot.sh <pi|opi> <out dir>    download, verify and unpack the boot set the repo pins" >&2
  echo "       fetch-rt-boot.sh --tag <pi|opi>        print the release tag the repo pins" >&2
  exit 2
}

kernel_inputs() {
  case "$1" in
    pi)
      printf '%s\n' kernel/rt.fragment kernel/rpi-lean.fragment kernel/build-rt-kernel.sh kernel/package-rt-boot.sh kernel/select-firmware.sh
      find kernel/patches/rpi -name '*.patch' 2>/dev/null || true
      ;;
    opi)
      printf '%s\n' kernel/opi.pin kernel/opi-rt.fragment kernel/opi-reliability.fragment kernel/opi-lean.fragment kernel/build-rt-kernel-opi.sh
      find kernel/patches/opi -name '*.patch' 2>/dev/null || true
      ;;
  esac
}

inputs_digest() {
  cd "$ROOT"
  manifest=""
  for f in $(kernel_inputs "$1" | LC_ALL=C sort); do
    [ -f "$f" ] || fail "kernel input $f is missing"
    blob=$(git hash-object "$f")
    manifest="$manifest$f $blob
"
  done
  audio=$(sh kernel/build-rt-kernel.sh --audio-requirements "$1")
  printf '%s%s\n' "$manifest" "$audio" | sha256sum | cut -c1-8
}

release_tag() {
  case "$1" in
    pi)
      commit=$(tr -d '[:space:]' < "$ROOT/kernel/rpi.commit")
      echo "$commit" | grep -Eq '^[0-9a-f]{40}$' || fail "kernel/rpi.commit must hold one full commit sha"
      digest=$(inputs_digest pi)
      echo "rt-boot-pi-$(echo "$commit" | cut -c1-12)-$digest"
      ;;
    opi)
      version=$(sed -n 's/^OPI_KERNEL_VERSION=//p' "$ROOT/kernel/opi.pin")
      [ -n "$version" ] || fail "kernel/opi.pin has no OPI_KERNEL_VERSION"
      digest=$(inputs_digest opi)
      echo "rt-boot-opi-$version-$digest"
      ;;
    *) usage ;;
  esac
}

if [ "${1:-}" = "--tag" ]; then
  [ $# -eq 2 ] || usage
  release_tag "$2"
  exit 0
fi
[ $# -eq 2 ] || usage
FAMILY="$1"
OUT="$2"
case "$FAMILY" in pi|opi) ;; *) usage ;; esac
TAG=$(release_tag "$FAMILY")
ASSET="$TAG.tar.gz"
REPO="${RT_BOOT_REPO:-${GITHUB_REPOSITORY:-}}"
[ -n "$REPO" ] || REPO=$(cd "$ROOT" && gh repo view --json nameWithOwner --jq .nameWithOwner)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
echo "[rt-boot] $FAMILY boot set: release $TAG of $REPO"
gh release download "$TAG" --repo "$REPO" --pattern "$ASSET" --pattern "$ASSET.sha256" --dir "$WORK" \
  || fail "release $TAG of $REPO cannot be downloaded: run build-rt-kernel$( [ "$FAMILY" = opi ] && echo -opi).yml on this commit; there is no fallback kernel"
[ -f "$WORK/$ASSET" ] || fail "release $TAG has no $ASSET: run build-rt-kernel$( [ "$FAMILY" = opi ] && echo -opi).yml on this commit; there is no fallback kernel"
[ -f "$WORK/$ASSET.sha256" ] || fail "release $TAG has no $ASSET.sha256"
( cd "$WORK" && sha256sum -c "$ASSET.sha256" >/dev/null ) || fail "$ASSET does not match its published sha256"
rm -rf "$OUT"
mkdir -p "$OUT"
tar -xzf "$WORK/$ASSET" -C "$OUT"
"$HERE/check-rt-kernel.sh" "$OUT"
echo "[rt-boot] $ASSET (sha256 $(cut -d' ' -f1 < "$WORK/$ASSET.sha256")) unpacked into $OUT"
