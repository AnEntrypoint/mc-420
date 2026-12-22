#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
SCRIPT="$PWD/kernel/select-firmware.sh"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0
for tool in modinfo objcopy xz zstd; do
  command -v "$tool" >/dev/null 2>&1 || { echo "select-firmware: $tool is needed"; exit 1; }
done

fake_module() {
  module_path=$1
  shift
  mkdir -p "$(dirname "$module_path")"
  printf 'license=GPL\000' > "$T/modinfo.bin"
  for firmware_name in "$@"; do printf 'firmware=%s\000' "$firmware_name" >> "$T/modinfo.bin"; done
  objcopy -I binary -O elf64-little --rename-section .data=.modinfo,alloc,load,readonly,data,contents "$T/modinfo.bin" "$module_path"
}

firmware_file() {
  mkdir -p "$SRC/$(dirname "$1")"
  echo "content of $1" > "$SRC/$1"
}

MODULES="$T/lib/modules/6.12.0-test"
fake_module "$MODULES/kernel/drivers/net/plain.ko" vendor/plain.bin vendor/not-in-the-tree.bin
fake_module "$MODULES/kernel/drivers/net/xz.ko" 'vendor/revision-*.bin'
xz "$MODULES/kernel/drivers/net/xz.ko"
fake_module "$MODULES/kernel/drivers/net/zstd.ko" vendor/through-link.bin
zstd -q --rm "$MODULES/kernel/drivers/net/zstd.ko"
fake_module "$MODULES/kernel/drivers/net/stored.ko" stored/zstd.fw stored/xz.fw
fake_module "$MODULES/kernel/drivers/net/links.ko" linkdir/inside.bin vendor/outside.bin ../escape.bin
fake_module "$MODULES/kernel/drivers/net/silent.ko"
printf 'builtin.license=GPL\000builtin.firmware=builtin/declared.bin\000' > "$MODULES/modules.builtin.modinfo"

SRC="$T/firmware"
for f in vendor/plain.bin vendor/revision-1.bin vendor/revision-2.bin vendor/undeclared.bin \
  other/undeclared.bin real/final.bin stored/zstd.fw.zst stored/xz.fw.xz realdir/inside.bin \
  builtin/declared.bin brcm/brcmfmac43455-sdio.txt cypress/cyfmac43455-sdio.bin \
  brcm/nested/deep.hcd regulatory.db regulatory.db.p7s; do
  firmware_file "$f"
done
ln -s middle.bin "$SRC/vendor/through-link.bin"
ln -s ../real/final.bin "$SRC/vendor/middle.bin"
ln -s ../cypress/cyfmac43455-sdio.bin "$SRC/brcm/brcmfmac43455-sdio.bin"
ln -s realdir "$SRC/linkdir"
echo "content from outside" > "$T/outside.bin"
echo "escaped" > "$T/escape.bin"
ln -s "$T/outside.bin" "$SRC/vendor/outside.bin"

EXPECTED="brcm/brcmfmac43455-sdio.bin
brcm/brcmfmac43455-sdio.txt
brcm/nested/deep.hcd
builtin/declared.bin
cypress/cyfmac43455-sdio.bin
linkdir/inside.bin
real/final.bin
regulatory.db
regulatory.db.p7s
stored/xz.fw.xz
stored/zstd.fw.zst
vendor/middle.bin
vendor/outside.bin
vendor/plain.bin
vendor/revision-1.bin
vendor/revision-2.bin
vendor/through-link.bin"

check() { if eval "$2"; then echo "select-firmware: $label: $1: yes"; else echo "select-firmware: $label: $1: NO"; fail=1; fi; }
listing() { ( cd "$1" && find . ! -type d | sed 's,^\./,,' | LC_ALL=C sort ); }

witness_shell() {
  label=$1
  shift
  DEST="$T/out-$label"
  out=$("$@" "$SCRIPT" "$MODULES" "$SRC" "$DEST" 2>&1)
  status=$?
  echo "$out"
  check "the selection succeeds" '[ "$status" = 0 ]'
  check "exactly the declared, linked and always-kept files are copied" '[ "$(listing "$DEST")" = "$EXPECTED" ]'
  check "links inside the tree stay links" '[ "$(readlink "$DEST/vendor/through-link.bin")" = middle.bin ] && [ "$(readlink "$DEST/brcm/brcmfmac43455-sdio.bin")" = ../cypress/cyfmac43455-sdio.bin ]'
  check "a link chain reads the final file" '[ "$(cat "$DEST/vendor/through-link.bin")" = "content of real/final.bin" ]'
  check "a link out of the tree becomes a file" '[ ! -L "$DEST/vendor/outside.bin" ] && [ "$(cat "$DEST/vendor/outside.bin")" = "content from outside" ]'
  check "a name that climbs out of the tree is refused" 'echo "$out" | grep -qF "skipped the declared name" && ! grep -rqF escaped "$DEST"'
  check "every copy equals its source" '[ -z "$(cd "$DEST" && find . ! -type d | while read -r f; do cmp -s "$f" "$SRC/$f" || echo "$f"; done)" ]'
  "$@" "$SCRIPT" "$MODULES" "$SRC" "$DEST" >/dev/null 2>&1
  second=$?
  check "a second run succeeds and changes nothing" '[ "$second" = 0 ] && [ "$(listing "$DEST")" = "$EXPECTED" ]'
  mkdir -p "$T/no-modules"
  check "a tree without modules fails" '! "$@" "$SCRIPT" "$T/no-modules" "$SRC" "$T/unused-$label" >/dev/null 2>&1'
  check "a destination inside the source fails" '! "$@" "$SCRIPT" "$MODULES" "$SRC" "$SRC/inside" >/dev/null 2>&1; r=$?; rmdir "$SRC/inside" 2>/dev/null; [ "$r" = 0 ]'
  mkdir -p "$T/broken"
  cp "$MODULES/kernel/drivers/net/plain.ko" "$T/broken/"
  echo "not a module" > "$T/broken/bad.ko"
  check "a module modinfo cannot read fails" '! "$@" "$SCRIPT" "$T/broken" "$SRC" "$T/broken-$label" >/dev/null 2>&1'
}

witness_shell sh sh
if command -v bash >/dev/null 2>&1; then witness_shell bash bash; fi
if command -v busybox >/dev/null 2>&1; then witness_shell ash busybox ash; fi
[ "$fail" = 0 ] && echo "select-firmware: PASS" || echo "select-firmware: FAIL"
exit "$fail"
