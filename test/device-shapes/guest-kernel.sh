#!/bin/sh
set -eu
[ $# -eq 1 ] || { echo "usage: test/device-shapes/guest-kernel.sh <deb-cache-dir>" >&2; exit 2; }
DEBS=$(mkdir -p "$1" && CDPATH= cd -- "$1" && pwd)
cached=$(find "$DEBS" -maxdepth 1 -name 'linux-modules-extra-*-generic_*.deb' | sort | tail -n 1)
if [ -n "$cached" ]; then
    release=$(basename "$cached" | sed 's/^linux-modules-extra-\(.*-generic\)_.*/\1/')
else
    release=$(apt-cache depends linux-image-generic | sed -n 's/^.*Depends: linux-image-\([0-9].*-generic\)$/\1/p' | head -n 1)
fi
[ -n "$release" ] || { echo "no generic kernel release in the archive or the cache" >&2; exit 1; }
for package in "linux-image-$release" "linux-modules-$release" "linux-modules-extra-$release"; do
    find "$DEBS" -maxdepth 1 -name "${package}_*.deb" | grep -q . && continue
    for attempt in 1 2 3; do
        (cd "$DEBS" && timeout 600 apt-get -q -o Acquire::Retries=5 -o Acquire::http::Timeout=30 download "$package") >&2 && break
        [ "$attempt" -lt 3 ] || exit 1
        sleep 15
    done
done
STAGE=$(mktemp -d "${RUNNER_TEMP:-/var/tmp}/guest-kernel.XXXXXX")
for package in "linux-image-$release" "linux-modules-$release" "linux-modules-extra-$release"; do
    dpkg-deb -x "$(find "$DEBS" -maxdepth 1 -name "${package}_*.deb" | sort | tail -n 1)" "$STAGE"
done
modules=$STAGE/lib/modules/$release
[ -d "$modules" ] || modules=$STAGE/usr/lib/modules/$release
[ -d "$modules" ] || { echo "no modules for $release in its packages" >&2; exit 1; }
find "$modules" -name 'snd-aloop.ko*' | grep -q . || { echo "no snd-aloop in the $release packages" >&2; exit 1; }
sudo mkdir -p /lib/modules
sudo cp -a "$modules" /lib/modules/
sudo cp -a "$STAGE/boot/." /boot/
sudo depmod -a "$release"
rm -rf "$STAGE"
echo "$release"
