#!/bin/sh
OWN="90:11:22:33:44:55"
HIGHER="f0:00:00:00:00:01"
LOWER="00:11:22:33:44:55"

iw() {
    case "$*" in
        "dev wlan0 scan")
            n=$(( $(cat "$D/scan_index") + 1 ))
            echo "$n" > "$D/scan_index"
            echo "scan $n" >> "$D/events"
            if [ -f "$D/scan.$n" ]; then
                cp "$D/scan.$n" "$D/last_scan"
                cat "$D/scan.$n"
            else
                : > "$D/last_scan"
            fi
            ;;
        "dev wlan0 link")
            if [ -f "$D/assoc" ]; then echo "Connected to $(cat "$D/assoc") (on wlan0)"; fi
            ;;
        "dev wlan0 info")
            if [ -f "$D/ap" ]; then printf '\ttype AP\n'; else printf '\ttype managed\n'; fi
            ;;
        "dev wlan0 station dump")
            if [ -f "$D/stations" ]; then cat "$D/stations"; fi
            ;;
    esac
    return 0
}

ip() {
    case "$*" in
        "-4 addr show"*) if [ -f "$D/ip_up" ]; then printf '    inet 192.168.4.7/24\n'; fi ;;
        "addr flush"*) rm -f "$D/ip_up" ;;
    esac
    return 0
}

pkill() {
    echo "pkill $*" >> "$D/events"
    case "$*" in
        *hostapd*) rm -f "$D/ap" ;;
        *wpa_supplicant*) rm -f "$D/assoc" ;;
    esac
    return 0
}

pgrep() { return 1; }

hostapd() {
    echo "hostapd $*" >> "$D/events"
    : > "$D/ap"
    return 0
}

dnsmasq() {
    echo "dnsmasq $*" >> "$D/events"
    return 0
}

wpa_supplicant() {
    echo "wpa_supplicant $*" >> "$D/events"
    if [ -f "$D/assoc_refused" ]; then
        return 0
    fi
    bssid="$(awk '/^BSS / { b = $2; sub(/\(.*/, "", b); print b; exit }' "$D/last_scan")"
    if [ -n "$bssid" ]; then
        echo "$bssid" > "$D/assoc"
        echo "wpa join $bssid" >> "$D/events"
    fi
    return 0
}

udhcpc() {
    echo "udhcpc $*" >> "$D/events"
    : > "$D/ip_up"
    return 0
}

sleep() {
    t=$(( $(cat "$D/clock") + $1 ))
    echo "$t" > "$D/clock"
    if [ "$t" -ge "$END_T" ]; then
        exit 0
    fi
    return 0
}

if [ "${1:-}" = child ]; then
    . "$2"
    exit 0
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TARGET="${AUTOAP_UNDER_TEST:-$SCRIPT_DIR/../../src/net/autoap.sh}"
ROOT="$(mktemp -d)"
FAILS=0
PASSES=0
CASE_FAILS=0
MESH_SSID=ticker
ASSOC_WAIT=2
SCAN_INTERVAL=15
AP_SCAN_IDLE=90
export MESH_SSID ASSOC_WAIT SCAN_INTERVAL AP_SCAN_IDLE

expect() {
    if [ "$1" = "$2" ]; then
        return 0
    fi
    echo "  expected $3 = [$1] got [$2]"
    CASE_FAILS=$((CASE_FAILS + 1))
}

role_now() {
    cat "$ROLE_DIR/wifi_role" 2>/dev/null || echo none
}

count_events() {
    awk -v p="$1" 'index($0, p) == 1 { n++ } END { print n + 0 }' "$D/events"
}

scan_at() {
    n=$1
    shift
    : > "$D/scan.$n"
    for bss in "$@"; do
        printf 'BSS %s(on wlan0) -- associated\n\tSSID: %s\n' "$bss" "$MESH_SSID" >> "$D/scan.$n"
    done
}

run_child() {
    rc=0
    sh "$0" child "$TARGET" > "$D/autoap.log" 2>&1 || rc=$?
    expect 0 "$rc" "autoap exit status"
}

case_ticker_after_hosting_joins() {
    scan_at 3 "$HIGHER"
    run_child
    expect sta "$(role_now)" "role after a higher-key ticker appears while hosting"
    expect 1 "$(count_events "hostapd")" "hosting started before the ticker appeared"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the ticker that appeared after hosting began"
}

case_ticker_after_hosting_with_stations() {
    scan_at 3 "$HIGHER"
    printf 'Station 02:00:00:00:00:09 (on wlan0)\n' > "$D/stations"
    run_child
    expect ap "$(role_now)" "role while a station is attached"
    expect 0 "$(count_events "wpa join")" "no join while a station is attached"
    expect 2 "$(count_events "scan ")" "no rescan while a station is attached"
}

case_boot_higher_key_ticker_joins() {
    scan_at 1 "$HIGHER"
    run_child
    expect sta "$(role_now)" "role with a higher-key ticker present at boot"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the boot-time ticker"
    expect 0 "$(count_events "hostapd")" "did not host"
}

case_boot_lower_key_ticker_joins() {
    scan_at 1 "$LOWER"
    run_child
    expect sta "$(role_now)" "role with a lower-key ticker present at boot"
    expect 1 "$(count_events "wpa join $LOWER")" "joined the boot-time ticker"
    expect 0 "$(count_events "hostapd")" "did not host"
}

case_hold_ticker_joins() {
    scan_at 2 "$HIGHER"
    run_child
    expect sta "$(role_now)" "role with a ticker appearing during the hold"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the ticker seen during the hold"
    expect 0 "$(count_events "hostapd")" "did not host"
}

case_own_beacon_is_not_a_peer() {
    scan_at 3 "$OWN"
    run_child
    expect ap "$(role_now)" "role when only our own beacon is seen"
    expect 0 "$(count_events "wpa join")" "no join on our own beacon"
    expect 1 "$(count_events "hostapd")" "hosting continued"
}

case_joined_sta_keeps_higher_key_host() {
    END_T=260
    scan_at 1 "$HIGHER"
    run_child
    expect sta "$(role_now)" "role after joining a higher-key host"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the higher-key host"
    expect 0 "$(count_events "hostapd")" "no takeover of the joined host"
}

case_refused_join_resumes_hosting() {
    : > "$D/assoc_refused"
    scan_at 3 "$HIGHER"
    run_child
    expect ap "$(role_now)" "role after a refused yield join"
    expect 2 "$(count_events "hostapd")" "hosting resumed after the refused join"
    expect 0 "$(count_events "wpa join")" "no association recorded"
}

run_case() {
    name=$1
    D="$ROOT/$name"
    mkdir -p "$D/run"
    printf '0' > "$D/scan_index"
    printf '0' > "$D/clock"
    printf '%s\n' "$OWN" > "$D/address"
    : > "$D/events"
    MAC_FILE="$D/address"
    ROLE_DIR="$D/run"
    CONF_DIR="$D"
    END_T=130
    CASE_FAILS=0
    export D MAC_FILE ROLE_DIR CONF_DIR END_T
    "$2"
    if [ "$CASE_FAILS" -eq 0 ]; then
        PASSES=$((PASSES + 1))
        echo "PASS $name"
    else
        FAILS=$((FAILS + 1))
        echo "FAIL $name"
        cat "$D/autoap.log"
    fi
}

run_case ticker-after-hosting-joins case_ticker_after_hosting_joins
run_case ticker-after-hosting-with-stations case_ticker_after_hosting_with_stations
run_case boot-higher-key-ticker-joins case_boot_higher_key_ticker_joins
run_case boot-lower-key-ticker-joins case_boot_lower_key_ticker_joins
run_case hold-ticker-joins case_hold_ticker_joins
run_case own-beacon-is-not-a-peer case_own_beacon_is_not_a_peer
run_case joined-sta-keeps-higher-key-host case_joined_sta_keeps_higher_key_host
run_case refused-join-resumes-hosting case_refused_join_resumes_hosting

rm -rf "$ROOT"
if [ "$FAILS" -eq 0 ]; then
    echo "ALL PASSED: $PASSES case(s)"
    exit 0
fi
echo "FAILED: $FAILS of $((PASSES + FAILS)) case(s)"
exit 1
