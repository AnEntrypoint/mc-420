#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/usb-host-state
mkdir -p "$OUT"
g++ -O1 -g -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -o "$OUT/usb-host-state" test/usb-host-state/test.cpp
"$OUT/usb-host-state"
