#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
DEVICE_FLAGS="-std=c++17 -O3 -DNDEBUG -fno-math-errno -fno-trapping-math"
CHECK_FLAGS="-Wall -Wextra -Werror -pthread"
case "${1:-host}" in
alpine)
    docker run --rm -v "$PWD":/w -w /w alpine:3.20 sh -c "apk add --no-cache build-base >/dev/null && g++ --version | head -n 1 && g++ $DEVICE_FLAGS $CHECK_FLAGS -o /tmp/pcm-format-neon test/pcm-format-neon/exhaustive.cpp && /tmp/pcm-format-neon"
    ;;
host)
    OUT=build/pcm-format-neon
    mkdir -p "$OUT"
    g++ --version | head -n 1
    g++ $DEVICE_FLAGS $CHECK_FLAGS -o "$OUT/exhaustive" test/pcm-format-neon/exhaustive.cpp
    "$OUT/exhaustive"
    ;;
*)
    echo "usage: $0 [host|alpine]" >&2
    exit 2
    ;;
esac
