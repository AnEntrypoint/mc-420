#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
LINK="$1"
OUT=build/link-bridge-real
mkdir -p "$OUT"
g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -pthread -DLINK_PLATFORM_LINUX=1 -DASIO_STANDALONE=1 \
    -Isrc -isystem "$LINK/include" -isystem "$LINK/modules/asio-standalone/asio/include" \
    -o "$OUT/real-link" test/link-bridge/real-link.cpp src/link/link_bridge.cpp
"$OUT/real-link"
