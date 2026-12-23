#!/bin/sh
set -eu
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="${1:-$REPO/build/portal}"
mkdir -p "$OUT"
sh "$REPO/portal/build.sh" "$OUT/aloop-portal" -Werror
g++ -std=c++17 -O1 -Wall -Wextra -I "$REPO/src" -o "$OUT/simulator" "$REPO/test/portal/simulator.cpp" -pthread
g++ -std=c++17 -O1 -Wall -Wextra -Werror -I "$REPO/src" -o "$OUT/surface" "$REPO/test/portal/surface.cpp"
"$OUT/surface" "$OUT/surface.map"
g++ -std=c++20 -O2 -Wall -Wextra -Werror -I "$REPO/src" -I "$REPO/portal" -o "$OUT/password" "$REPO/test/portal/password.cpp"
"$OUT/password"
node "$REPO/test/portal/protocol.mjs" "$OUT/aloop-portal" "$OUT/simulator" "$OUT/runs"
if unshare -Urn ip link set lo up 2>/dev/null; then unshare -Urn node "$REPO/test/portal/link-lost.mjs" "$OUT/aloop-portal" "$OUT/simulator" "$OUT/runs"
elif sudo -n unshare -n ip link set lo up 2>/dev/null; then sudo -n unshare -n "$(command -v node)" "$REPO/test/portal/link-lost.mjs" "$OUT/aloop-portal" "$OUT/simulator" "$OUT/runs"
else echo "not tried: no network of its own may be made here"; fi

rm -rf "$OUT/ovl" "$OUT/work"
mkdir -p "$OUT/ovl/etc/init.d" "$OUT/work"
(
  ROOT="$REPO"
  PORTAL_CXX=g++
  . "$REPO/image/lib-boot-tree.sh"
  boot_tree_portal "$OUT/ovl" "$OUT/work"
)
for path in opt/aloop/aloop-portal opt/aloop/web/index.html.br opt/aloop/web/settings.json etc/init.d/aloop-portal; do
  [ -s "$OUT/ovl/$path" ] || { echo "FAIL the image tree lacks $path"; exit 1; }
done
[ "$(wc -l < "$OUT/ovl/opt/aloop/web/assets.tsv")" -ge 6 ] || { echo "FAIL the image tree publishes too few files"; exit 1; }
node "$REPO/test/portal/protocol.mjs" "$OUT/ovl/opt/aloop/aloop-portal" "$OUT/simulator" "$OUT/runs"
