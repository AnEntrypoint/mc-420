#!/bin/sh
set -u
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
SCRIPT="${PROMOTE_UNDER_TEST:-$REPO/tools/pi-window/promote-tryboot.sh}"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
FAILED=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILED=1; }
C="$T/card"

cat > "$T/stubs.sh" <<'STUB'
n=0
step() {
  n=$((n + 1))
  [ "$n" != "${CUT:-0}" ] || kill -9 $$
}
cp() {
  if [ "$((n + 1))" = "${CUT:-0}" ]; then command head -c $(($(command wc -c < "$1") / 2)) "$1" > "$2"; fi
  step
  command cp "$@"
}
mv() { step; command mv "$@"; }
rm() { step; command rm "$@"; }
sync() { step; }
mount() { :; }
df() {
  echo "Filesystem 1024-blocks Used Available Capacity Mounted"
  echo "card 262144 1 ${FREE_KIB:-90000} 1% /card"
}
STUB

image() { printf '%s %s\nbody body body body body body body body\nEND\n' "$1" "$2" > "$3"; }

fresh_card() {
  command rm -rf "$C"
  mkdir -p "$C/boot"
  printf 'kernel=boot/vmlinuz-rpi\ninitramfs boot/initramfs-rpi\narm_64bit=1\ninclude usercfg.txt\n' > "$C/config.txt"
  printf 'quiet panic=10\n' > "$C/cmdline.txt"
  printf 'quiet panic=10 apkovl=/media/mmcblk0p1/trial.ovl.gz panic=10\n' > "$C/cmdline-trial.txt"
  printf 'kernel=boot/vmlinuz-trial\ninitramfs boot/initramfs-trial\narm_64bit=1\ninclude usercfg.txt\ncmdline=cmdline-trial.txt\n' > "$C/tryboot.txt"
  for part in vmlinuz initramfs modloop; do
    image OLD "$part" "$C/boot/$part-rpi"
    image NEW "$part" "$C/boot/$part-trial"
  done
  image OLD ovl "$C/aloop.apkovl.tar.gz"
  image NEW ovl "$C/trial.ovl.gz"
  command cp "$C/config.txt" "$T/config.orig"
}

version() {
  [ -f "$1" ] && [ "$(tail -n 1 "$1")" = END ] || { echo broken; return; }
  head -n 1 "$1" | cut -d' ' -f1
}

boot_problem() {
  kernel=$(sed -n 's/^kernel=//p' "$C/config.txt" 2>/dev/null)
  initrd=$(sed -n 's/^initramfs //p' "$C/config.txt" 2>/dev/null)
  [ -n "$kernel" ] && [ -n "$initrd" ] || { echo "config.txt names no kernel"; return; }
  cmdfile=$(sed -n 's/^cmdline=//p' "$C/config.txt")
  cmdfile=${cmdfile:-cmdline.txt}
  [ -f "$C/$cmdfile" ] || { echo "no $cmdfile"; return; }
  ovl=$(sed -n 's|.*apkovl=/media/mmcblk0p1/\([^ ]*\).*|\1|p' "$C/$cmdfile")
  if [ -z "$ovl" ]; then
    set -- "$C"/*.apkovl.tar.gz*
    [ "$#" = 1 ] && [ -f "$1" ] || { echo "the overlay search finds $* "; return; }
    ovl=${1##*/}
  fi
  v=$(version "$C/$kernel")
  [ "$v" != broken ] || { echo "$kernel is missing or torn"; return; }
  [ "$(version "$C/$initrd")" = "$v" ] || { echo "$initrd is not the $v initramfs"; return; }
  [ "$(version "$C/$ovl")" = "$v" ] || { echo "$ovl is not the $v overlay"; return; }
  for m in "$C"/boot/modloop*; do
    [ "$(version "$m")" = "$v" ] && return
  done
  echo "no whole $v modloop"
}

holds() {
  [ "$(version "$C/boot/vmlinuz-$1")" = "$2" ] && [ "$(version "$C/boot/initramfs-$1")" = "$2" ] && [ "$(version "$C/boot/modloop-$1")" = "$2" ]
}

promoted() {
  cmp -s "$C/config.txt" "$T/config.orig" && holds rpi NEW && holds trial OLD &&
    [ "$(version "$C/aloop.apkovl.tar.gz")" = NEW ] && [ "$(version "$C/trial.ovl.gz")" = OLD ] &&
    [ -z "$(ls "$C" "$C/boot" | grep -E 'prev|new|switched|config\.rpi|config\.trial')" ]
}

promote() {
  { ( CUT="${1:-0}" CARD="$C" sh -c '. "$1"; . "$2"; echo "$n" > "$3"' sh "$T/stubs.sh" "$SCRIPT" "$T/count" ); } > "$T/log" 2>&1
}

fresh_card
promote && promoted && [ -z "$(boot_problem)" ] && pass "a promotion without a power cut boots the trial set and keeps the previous one as the trial set" || fail "plain promotion: $(cat "$T/log")"
steps=$(cat "$T/count")

unbootable=""
unfinished=""
cut=1
while [ "$cut" -le "$steps" ]; do
  fresh_card
  promote "$cut"
  problem=$(boot_problem)
  [ -z "$problem" ] || unbootable="$unbootable [$cut: $problem]"
  if ! promoted; then
    promote
    promoted && [ -z "$(boot_problem)" ] || unfinished="$unfinished $cut"
  fi
  cut=$((cut + 1))
done
[ -z "$unbootable" ] && pass "the card boots after a power cut at any of the $steps steps" || fail "unbootable after a cut at step$unbootable"
[ -z "$unfinished" ] && pass "running it again finishes the promotion after any cut" || fail "not finished after a cut at step$unfinished"

twice=""
first=1
while [ "$first" -le "$steps" ]; do
  second=1
  while [ "$second" -le "$steps" ]; do
    fresh_card
    promote "$first"
    promoted && break
    promote "$second"
    problem=$(boot_problem)
    [ -z "$problem" ] || twice="$twice [$first then $second: $problem]"
    if ! promoted; then
      promote
      promoted || twice="$twice [$first then $second: not finished]"
    fi
    second=$((second + 5))
  done
  first=$((first + 1))
done
[ -z "$twice" ] && pass "a second power cut while it finishes leave a bootable card that the next run finishes" || fail "after two cuts:$twice"

fresh_card
FREE_KIB=0 promote
[ "$?" != 0 ] && grep -q "nothing changed" "$T/log" && cmp -s "$C/config.txt" "$T/config.orig" && holds rpi OLD && holds trial NEW && pass "a card without room for the copy is left alone" || fail "full card: $(cat "$T/log")"

fresh_card
command rm "$C/boot/modloop-trial"
promote
[ "$?" != 0 ] && cmp -s "$C/config.txt" "$T/config.orig" && holds rpi OLD && pass "an incomplete trial set is not promoted" || fail "incomplete trial set: $(cat "$T/log")"
exit $FAILED
