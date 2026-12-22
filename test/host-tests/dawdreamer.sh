#!/bin/sh
set -eu
DEST=${1:?usage: test/host-tests/dawdreamer.sh <directory to unpack the pinned DawDreamer wheel into>}
case "$(uname -m)" in
  aarch64)
    URL=https://files.pythonhosted.org/packages/ef/49/db042fdf577fa216d9b0004c80605286a356b807f6bb38ca3f5dd64c1b5c/dawdreamer-0.9.0-cp312-cp312-manylinux_2_34_aarch64.whl
    SHA256=c54166ce08ee37ed2abb5cab718e9e3375cf8d22d4980a52c71f4eb6e2604e84
    ;;
  x86_64)
    URL=https://files.pythonhosted.org/packages/68/49/962eb7044e97076dc931d143fd78ef1ebb7a866c1e9efe3cdd02d18476b1/dawdreamer-0.9.0-cp312-cp312-manylinux_2_34_x86_64.whl
    SHA256=9daf556b0f49b65d14f0504cc3a118c85f0c034eeb51b02e5a267bf42779c6f7
    ;;
  *)
    echo "no pinned DawDreamer wheel for $(uname -m)" >&2
    exit 1
    ;;
esac
rm -rf "$DEST" "$DEST.whl"
mkdir -p "$DEST"
curl -fsSL --retry 3 -o "$DEST.whl" "$URL"
echo "$SHA256  $DEST.whl" | sha256sum -c -
python3 -I -m zipfile -e "$DEST.whl" "$DEST"
rm -f "$DEST.whl"
DEST=$(cd "$DEST" && pwd)
echo "DawDreamer 0.9.0 unpacked at $DEST"
[ -z "${GITHUB_ENV:-}" ] || echo "ALOOP_DAWDREAMER=$DEST" >> "$GITHUB_ENV"
