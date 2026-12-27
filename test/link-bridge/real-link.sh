#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
LINK="$1"
OUT=build/link-bridge-real
mkdir -p "$OUT"
for name in real-link loop-quantum late-peer; do
    g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -pthread -DLINK_PLATFORM_LINUX=1 -DASIO_STANDALONE=1 \
        -Isrc -isystem "$LINK/include" -isystem "$LINK/modules/asio-standalone/asio/include" \
        -o "$OUT/$name" "test/link-bridge/$name.cpp" src/link/link_bridge.cpp
    "$OUT/$name"
done
