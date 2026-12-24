#!/bin/sh
set -eu
TARGET="${1:?usage: check-rt-kernel.sh <boot set dir | kernel dir | kernel config file>}"
fail() { echo "[rt-check] $*" >&2; exit 1; }

absolute() { (cd "$(dirname "$1")" && echo "$(pwd)/$(basename "$1")"); }

release_files_in() {
  for f in "$1/boot/aloop-rt-kernel.release" "$1/boot/aloop-rt-kernel-2712.release" "$1/kernel.release" "$1/aloop-rt-kernel.release" "$1/aloop-rt-kernel-2712.release"; do
    [ -f "$f" ] && echo "$f"
  done
  return 0
}

kernel_image_for() {
  case "$1" in
    */boot/aloop-rt-kernel.release) echo "${1%/boot/*}/boot/vmlinuz-rpi" ;;
    */boot/aloop-rt-kernel-2712.release) echo "${1%/boot/*}/kernel_2712.img" ;;
    */kernel.release) echo "$(dirname "$1")/Image" ;;
  esac
}

commit_file_for() {
  case "$1" in
    */kernel.release) echo "$(dirname "$1")/kernel.commit" ;;
    *) echo "$(dirname "$1")/aloop-rt-kernel.commit" ;;
  esac
}

check_pair() {
  release_file="$1"; config="$2"
  release=$(tr -d '[:space:]' < "$release_file")
  case "$release" in
    *-aloop-rt*) ;;
    *) fail "$release_file names $release, which lacks the -aloop-rt localversion" ;;
  esac
  [ -f "$config" ] || fail "no kernel config $config for $release"
  grep -q '^CONFIG_PREEMPT_RT=y$' "$config" || fail "$config for $release is not PREEMPT_RT"
  for opt in CONFIG_SOFTLOCKUP_DETECTOR CONFIG_BOOTPARAM_SOFTLOCKUP_PANIC CONFIG_BOOTPARAM_HUNG_TASK_PANIC CONFIG_NF_TABLES_INET CONFIG_SQUASHFS_ZSTD CONFIG_OVERLAY_FS; do
    grep -q "^$opt=y$" "$config" || fail "$config for $release lacks $opt=y"
  done
  grep -Eq '^CONFIG_NF_TABLES=(y|m)$' "$config" || fail "$config for $release lacks CONFIG_NF_TABLES"
  image=$(kernel_image_for "$release_file")
  if [ -n "$image" ] && [ -f "$image" ]; then
    grep -aqF "Linux version $release (" "$image" || fail "$image is not the $release kernel"
  fi
  commit_file=$(commit_file_for "$release_file")
  commit=unknown
  [ -f "$commit_file" ] && commit=$(tr -d '\n' < "$commit_file")
  pages=4K
  grep -q '^CONFIG_ARM64_16K_PAGES=y$' "$config" && pages=16K
  grep -q '^CONFIG_ARM64_64K_PAGES=y$' "$config" && pages=64K
  echo "release $release commit $commit PREEMPT_RT pages $pages"
}

if [ -f "$TARGET" ]; then
  CONFIG=$(absolute "$TARGET")
  DIR=$(dirname "$CONFIG")
  WANTED=$(basename "$CONFIG" | sed -n 's/^config-//p')
  MATCHED=""
  for f in $(release_files_in "$DIR"); do
    if [ -z "$WANTED" ] || [ "$(tr -d '[:space:]' < "$f")" = "$WANTED" ]; then MATCHED="$f"; break; fi
  done
  [ -n "$MATCHED" ] || fail "no kernel.release or aloop-rt-kernel.release beside $CONFIG names its kernel"
  check_pair "$MATCHED" "$CONFIG"
elif [ -d "$TARGET" ]; then
  DIR=$(cd "$TARGET" && pwd)
  FOUND=$(release_files_in "$DIR")
  [ -n "$FOUND" ] || fail "$DIR holds no kernel.release or boot/aloop-rt-kernel.release: not a PREEMPT_RT boot set"
  for f in $FOUND; do
    check_pair "$f" "$(dirname "$f")/config-$(tr -d '[:space:]' < "$f")"
  done
else
  fail "$TARGET is neither a boot set directory nor a kernel config file"
fi
