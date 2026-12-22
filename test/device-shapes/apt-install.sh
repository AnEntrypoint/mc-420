#!/bin/sh
set -u
[ $# -ge 2 ] || { echo "usage: test/device-shapes/apt-install.sh <deb-cache-dir> <apt-get install arguments...>"; exit 2; }
DEBS=$1
shift
mkdir -p "$DEBS"
PATIENT_APT="-q -o Acquire::Retries=5 -o Acquire::http::Timeout=30 -o Acquire::https::Timeout=30 -o DPkg::Lock::Timeout=120"
find "$DEBS" -maxdepth 1 -name '*.deb' -exec sudo cp -t /var/cache/apt/archives/ {} +
for attempt in 1 2 3; do
    if timeout 300 sudo apt-get $PATIENT_APT update &&
        timeout 600 sudo env DEBIAN_FRONTEND=noninteractive apt-get $PATIENT_APT install -y "$@"; then
        find /var/cache/apt/archives -maxdepth 1 -name '*.deb' -exec cp -t "$DEBS"/ {} +
        exit 0
    fi
    echo "apt attempt $attempt of 3 failed"
    sleep 15
done
exit 1
