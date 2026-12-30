#!/bin/sh
set -u
repo=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0
echo "1000.55 1.00" > "$work/uptime"
printf '#!/bin/sh\necho "restarts $*"\n' > "$work/reboot"
chmod 755 "$work/reboot"
ask() { ALOOP_RESTART_HELD="$work/held" ALOOP_UPTIME="$work/uptime" ALOOP_REBOOT="$work/reboot" ALOOP_RESTART_BY="$1" "$repo/tools/netboot/etc/restart-guard" -f 2>&1; }
expect() {
    said=$(ask "$2")
    code=$?
    case "$said" in
        *"$3"*) [ "$code" = "$4" ] && { echo "ok   $1"; return; } ;;
    esac
    echo "FAIL $1: $code $said"
    failures=$((failures + 1))
}
expect "a board nobody holds restarts" "" "restarts -f" 0
echo "1600 mc-420-night" > "$work/held"
expect "a held board refuses and says who holds it and how long" "" "mc-420-night plays this MC-420 for up to 600 s" 1
expect "somebody else's name does not open it" "mc-420-bench" "reboot refused" 1
expect "its holder restarts it" "mc-420-night" "restarts -f" 0
echo "900 mc-420-night" > "$work/held"
expect "a hold that has run out stops nothing" "" "restarts -f" 0
if [ "$failures" = 0 ]; then echo PASS; else echo "FAIL $failures"; exit 1; fi
