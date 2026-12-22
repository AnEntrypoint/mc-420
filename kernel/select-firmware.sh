#!/bin/sh
set -eu
USAGE="usage: select-firmware.sh <lib/modules/<release> dir> <firmware source dir> <firmware dest dir>"
MODULE_DIR="${1:?$USAGE}"
SOURCE_ARG="${2:?$USAGE}"
DEST_ARG="${3:?$USAGE}"
ALWAYS_KEPT="brcm cypress regulatory.db*"
fail() { echo "[select-firmware] $*" >&2; exit 1; }
warn() { echo "[select-firmware] $*" >&2; }

[ -d "$MODULE_DIR" ] || fail "$MODULE_DIR is not a directory"
[ -d "$SOURCE_ARG" ] || fail "$SOURCE_ARG is not a directory"
command -v modinfo >/dev/null 2>&1 || fail "modinfo is not on PATH"
SOURCE=$(cd "$SOURCE_ARG" && pwd -P)
mkdir -p "$DEST_ARG"
DEST=$(cd "$DEST_ARG" && pwd -P)
case "$DEST/" in
  "$SOURCE/"*) fail "the destination $DEST lies inside the source $SOURCE" ;;
esac
case "$SOURCE/" in
  "$DEST/"*) fail "the source $SOURCE lies inside the destination $DEST" ;;
esac
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

find "$MODULE_DIR" -type f \( -name '*.ko' -o -name '*.ko.gz' -o -name '*.ko.xz' -o -name '*.ko.zst' \) > "$WORK/modules"
MODULE_COUNT=$(wc -l < "$WORK/modules" | tr -d ' ')
[ "$MODULE_COUNT" -gt 0 ] || fail "no kernel modules under $MODULE_DIR"
xargs modinfo -F firmware < "$WORK/modules" > "$WORK/declared" || fail "modinfo could not read every module under $MODULE_DIR"
if [ -f "$MODULE_DIR/modules.builtin.modinfo" ]; then
  tr '\000' '\n' < "$MODULE_DIR/modules.builtin.modinfo" | sed -n 's/^[^.]*\.firmware=//p' >> "$WORK/declared"
fi
DECLARED_COUNT=$(sed '/^$/d' "$WORK/declared" | sort -u | tee "$WORK/names" | wc -l | tr -d ' ')
for pattern in $ALWAYS_KEPT; do
  printf '%s\n' "$pattern" >> "$WORK/names"
done

entry_is_copied() {
  [ -e "$DEST/$1" ] || [ -L "$DEST/$1" ]
}

queue_matches() {
  name=$1
  while :; do
    case "$name" in
      /*) name=${name#/} ;;
      *) break ;;
    esac
  done
  case "/$name/" in
    //|*/../*) warn "skipped the declared name '$1': it leaves the firmware tree"; return 0 ;;
  esac
  matched=0
  for candidate in "$name" "$name.zst" "$name.xz" "$name.gz"; do
    for path in "$SOURCE"/$candidate; do
      [ -e "$path" ] || [ -L "$path" ] || continue
      printf '%s\n' "${path#"$SOURCE"/}" >> "$WORK/pending"
      matched=1
    done
  done
  [ "$matched" = 1 ] && echo "$1" >> "$WORK/found"
  return 0
}

take_symlink() {
  entry=$1
  link=$(readlink "$SOURCE/$entry")
  case "$link" in
    /*) resolved=$link ;;
    *) resolved=$(dirname "$SOURCE/$entry")/$link ;;
  esac
  parent=$(cd "$(dirname "$resolved")" 2>/dev/null && pwd -P) || parent=
  base=$(basename "$resolved")
  case "$base" in
    .) target=$parent ;;
    ..) target=$(dirname "$parent") ;;
    *) target=$parent/$base ;;
  esac
  case "$link" in
    /*) inside=no ;;
    *) case "$target/" in "$SOURCE/"*) inside=yes ;; *) inside=no ;; esac ;;
  esac
  [ -n "$parent" ] || inside=no
  if [ "$inside" = yes ]; then
    ln -s "$link" "$DEST/$entry"
    [ -e "$target" ] || [ -L "$target" ] || { warn "$entry points at $link, which is missing"; return 0; }
    printf '%s\n' "${target#"$SOURCE"/}" >> "$WORK/next"
  elif [ -e "$SOURCE/$entry" ]; then
    cp -RL "$SOURCE/$entry" "$DEST/$entry"
    echo "$entry" >> "$WORK/dereferenced"
  else
    warn "$entry points at $link, which is outside $SOURCE and missing"
  fi
}

take() {
  entry=$1
  [ -n "$entry" ] || return 0
  if [ -L "$SOURCE/$entry" ]; then
    entry_is_copied "$entry" && return 0
    mkdir -p "$DEST/$(dirname "$entry")"
    take_symlink "$entry"
  elif [ -d "$SOURCE/$entry" ]; then
    mkdir -p "$DEST/$entry"
    find "$SOURCE/$entry" -mindepth 1 -maxdepth 1 | while IFS= read -r child; do
      printf '%s\n' "${child#"$SOURCE"/}"
    done >> "$WORK/next"
  elif [ -f "$SOURCE/$entry" ]; then
    entry_is_copied "$entry" && return 0
    mkdir -p "$DEST/$(dirname "$entry")"
    cp -p "$SOURCE/$entry" "$DEST/$entry"
  fi
}

: > "$WORK/pending"
: > "$WORK/found"
: > "$WORK/dereferenced"
SAVED_IFS=$IFS
IFS='
'
while IFS= read -r name; do
  [ -n "$name" ] && queue_matches "$name"
done < "$WORK/names"
IFS=$SAVED_IFS

while [ -s "$WORK/pending" ]; do
  : > "$WORK/next"
  while IFS= read -r entry; do
    take "$entry"
  done < "$WORK/pending"
  sort -u "$WORK/next" > "$WORK/pending"
done

BROKEN=$(find "$DEST" -type l | while IFS= read -r link_path; do [ -e "$link_path" ] || echo "$link_path"; done)
[ -z "$BROKEN" ] || warn "links in $DEST that do not resolve: $(echo "$BROKEN" | tr '\n' ' ')"
FOUND_COUNT=$(sort -u "$WORK/found" | wc -l | tr -d ' ')
FILES=$(find "$DEST" -type f | wc -l | tr -d ' ')
LINKS=$(find "$DEST" -type l | wc -l | tr -d ' ')
SIZE_KB=$(du -sk "$DEST" | cut -f1)
echo "[select-firmware] $MODULE_COUNT modules declare $DECLARED_COUNT firmware names, $FOUND_COUNT of them (with $ALWAYS_KEPT) found in $SOURCE: $FILES files and $LINKS links, $SIZE_KB KiB in $DEST"
