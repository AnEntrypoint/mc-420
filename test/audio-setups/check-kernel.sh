#!/bin/sh
set -eu
usage="usage: check-kernel.sh <board> <kernel .config> <overlays dir> [audio-setups.conf]"
board=${1:?$usage}
kernel_config=${2:?$usage}
overlays_dir=${3:?$usage}
here=$(cd "$(dirname "$0")" && pwd)
table=${4:-$here/../../config/audio-setups.conf}
header='name|boards|overlay|dtparams|card|hat|capture|playback|formats|rates|mixer|kconfig'

[ -r "$kernel_config" ] || { echo "check-kernel: cannot read kernel config $kernel_config" >&2; exit 2; }
[ -d "$overlays_dir" ] || { echo "check-kernel: overlays directory $overlays_dir does not exist" >&2; exit 2; }
[ -r "$table" ] || { echo "check-kernel: cannot read $table" >&2; exit 2; }
[ "$(head -n 1 "$table")" = "$header" ] || { echo "check-kernel: $table does not start with $header" >&2; exit 2; }

rows=0
missing=0

report_missing() {
  echo "check-kernel: $board: $1"
  missing=$((missing + 1))
}

check_overlays() {
  [ "$2" = "-" ] && return 0
  saved_ifs=$IFS
  IFS=';'
  set -f
  for overlay_with_params in $2; do
    overlay=${overlay_with_params%%,*}
    [ -f "$overlays_dir/$overlay.dtbo" ] || report_missing "$1 needs overlay $overlay.dtbo, absent from $overlays_dir"
  done
  set +f
  IFS=$saved_ifs
}

check_kconfig() {
  [ "$2" = "-" ] && return 0
  saved_ifs=$IFS
  IFS=','
  set -f
  for symbol in $2; do
    grep -Eq "^CONFIG_${symbol}=(y|m)\$" "$kernel_config" || report_missing "$1 needs CONFIG_${symbol}=y or =m, $(grep -E "^(# )?CONFIG_${symbol}[= ]" "$kernel_config" || echo 'absent')"
  done
  set +f
  IFS=$saved_ifs
}

while IFS='|' read -r name boards overlays _ _ _ _ _ _ _ _ kconfig || [ -n "$name" ]; do
  [ "$name" = "name" ] && continue
  case ",$boards," in
    *",$board,"*) ;;
    *) continue ;;
  esac
  rows=$((rows + 1))
  check_overlays "$name" "$overlays"
  check_kconfig "$name" "$kconfig"
done < "$table"

if [ "$rows" -eq 0 ]; then
  echo "check-kernel: no row of $table runs on $board" >&2
  exit 2
fi
if [ "$missing" -gt 0 ]; then
  echo "check-kernel: $board: $missing missing across $rows rows" >&2
  exit 1
fi
echo "check-kernel: $board: $rows rows, every overlay and CONFIG symbol present"
