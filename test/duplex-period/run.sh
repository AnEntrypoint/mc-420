set -eu
cd "$(dirname "$0")/../.."
OUT=build/duplex-period
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/duplex-period" test/duplex-period/test.cpp
"$OUT/duplex-period"
