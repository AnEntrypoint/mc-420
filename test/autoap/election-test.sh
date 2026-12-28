#!/bin/sh
OWN="90:11:22:33:44:55"
HIGHER="f0:00:00:00:00:01"
LOWER="00:11:22:33:44:55"

ip() {
    [ ! -f "$D/no_interface" ] || return 1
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

pgrep() {
    case "$*" in
        *hostapd*) [ -f "$D/ap" ] ;;
        *) return 1 ;;
    esac
}

hostapd() {
    echo "hostapd $*" >> "$D/events"
    if [ -f "$D/hostapd_fails" ]; then
        return 1
    fi
    : > "$D/ap"
    return 0
}

dnsmasq() {
    echo "dnsmasq $*" >> "$D/events"
    return 0
}

wpa_supplicant() {
    conf=""
    while [ "$#" -gt 0 ]; do
        if [ "$1" = "-c" ]; then conf="$2"; fi
        shift
    done
    cfg_bssid="$(awk -F= '/^[ \t]*bssid=/ { gsub(/[ \t]/, "", $2); print $2; exit }' "$conf" 2>/dev/null)"
    echo "wpa_supplicant bssid=${cfg_bssid:-none}" >> "$D/events"
    if [ -f "$D/assoc_refused" ]; then
        return 0
    fi
    if [ -n "$cfg_bssid" ]; then
        if awk -v b="$cfg_bssid" '/^BSS / { x = $2; sub(/\(.*/, "", x); if (x == b) found = 1 } END { exit (found ? 0 : 1) }' "$D/last_scan"; then
            bssid="$cfg_bssid"
        else
            bssid=""
        fi
    else
        bssid="$(awk '/^BSS / { b = $2; sub(/\(.*/, "", b); print b; exit }' "$D/last_scan")"
    fi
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
    if [ -f "$D/hostapd_heals_at" ] && [ "$t" -ge "$(cat "$D/hostapd_heals_at")" ]; then
        rm -f "$D/hostapd_fails" "$D/hostapd_heals_at"
    fi
    if [ -f "$D/drop_at" ] && [ "$t" -ge "$(cat "$D/drop_at")" ]; then
        rm -f "$D/assoc" "$D/drop_at"
    fi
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
REPO_CONF="$SCRIPT_DIR/../../src/net/config/wpa_supplicant.conf"
ROOT="$(mktemp -d)"
STUB_BIN="$ROOT/bin"
mkdir -p "$STUB_BIN"
cat > "$STUB_BIN/iw" <<'STUB'
#!/bin/sh
case "$*" in
    "dev wlan0 scan")
        n=$(( $(cat "$D/scan_index") + 1 ))
        echo "$n" > "$D/scan_index"
        if [ -f "$D/ap" ]; then ap_state=up; else ap_state=down; fi
        echo "scan $n ap=$ap_state t=$(cat "$D/clock")" >> "$D/events"
        if [ -f "$D/scan_hangs" ]; then
            exec sleep 120
        fi
        if [ -f "$D/scan_knocks_ap" ]; then
            rm -f "$D/ap"
        fi
        if [ -f "$D/scan_blind_while_ap" ] && [ "$ap_state" = up ]; then
            : > "$D/last_scan"
        elif [ -f "$D/scan.$n" ]; then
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
        if [ -f "$D/info_fails_once" ]; then rm -f "$D/info_fails_once"; exit 1; fi
        if [ -f "$D/ap" ]; then printf '\ttype AP\n'; else printf '\ttype managed\n'; fi
        ;;
    "dev wlan0 station dump")
        if [ -f "$D/dump_fails" ]; then exit 1; fi
        if [ -f "$D/stations" ]; then cat "$D/stations"; fi
        if [ -f "$D/stations_window" ]; then
            read -r from until < "$D/stations_window"
            now=$(cat "$D/clock")
            if [ "$now" -ge "$from" ] && [ "$now" -lt "$until" ]; then printf 'Station 02:00:00:00:00:09 (on wlan0)\n'; fi
        fi
        ;;
esac
exit 0
STUB
chmod 755 "$STUB_BIN/iw"
PATH="$STUB_BIN:$PATH"
export PATH
FAILS=0
PASSES=0
CASE_FAILS=0
MESH_SSID=ticker
ASSOC_WAIT=2
SCAN_INTERVAL=15
AP_SCAN_IDLE=90
SCAN_TIMEOUT=1
export MESH_SSID ASSOC_WAIT SCAN_INTERVAL AP_SCAN_IDLE SCAN_TIMEOUT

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
    timeout -s KILL 20 sh "$0" child "$TARGET" > "$D/autoap.log" 2>&1 || rc=$?
    expect 0 "$rc" "autoap exit status"
    expect 0 "$(count_events "wpa_supplicant bssid=none")" "joins sent without an elected bssid"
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
    expect 2 "$(count_events "hostapd")" "hosting restarted after the AP-down scan found only our own beacon"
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

case_boot_join_carries_elected_bssid() {
    scan_at 1 "$HIGHER" "$LOWER"
    run_child
    expect sta "$(role_now)" "role after booting into two visible hosts"
    expect 1 "$(count_events "wpa_supplicant bssid=$LOWER")" "join config pins the elected lowest-key bssid"
    expect 1 "$(count_events "wpa join $LOWER")" "associated with the elected bssid"
    expect 0 "$(count_events "wpa join $HIGHER")" "did not associate with the first-listed (strongest) host"
}

case_yield_join_carries_elected_bssid() {
    scan_at 3 "$HIGHER" "$LOWER"
    run_child
    expect sta "$(role_now)" "role after yielding to two visible hosts"
    expect 1 "$(count_events "wpa_supplicant bssid=$LOWER")" "yield join config pins the elected bssid"
    expect 1 "$(count_events "wpa join $LOWER")" "yield associated with the elected bssid"
    expect 0 "$(count_events "wpa join $HIGHER")" "yield did not associate with the first-listed host"
}

case_reconnect_without_visible_host_sends_no_join() {
    printf '30' > "$D/drop_at"
    scan_at 1 "$HIGHER"
    run_child
    expect ap "$(role_now)" "role after the reconnect limit with no host visible"
    expect 1 "$(count_events "wpa_supplicant")" "only the boot join reached wpa_supplicant"
    expect 1 "$(count_events "wpa join $HIGHER")" "boot join associated with the elected bssid"
}

case_scan_empty_restarts_hosting() {
    scan_at 3
    run_child
    expect ap "$(role_now)" "role when the AP-down scan returns nothing"
    expect 0 "$(count_events "wpa join")" "no yield when the AP-down scan returns nothing"
    expect 2 "$(count_events "hostapd")" "hostapd restarted after the AP-down scan found no host"
    expect 1 "$(count_events "scan 3 ap=down")" "the scan ran with hostapd down"
}

case_ticker_visible_only_with_ap_down_joins() {
    : > "$D/scan_blind_while_ap"
    scan_at 3 "$HIGHER"
    run_child
    expect sta "$(role_now)" "role when the ticker is visible only with hostapd down"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the ticker the AP-down scan found"
    expect 1 "$(count_events "hostapd")" "hosting ran once before the window"
}

case_scan_empty_knocks_ap_restarts_hosting() {
    : > "$D/scan_knocks_ap"
    scan_at 3
    run_child
    expect ap "$(role_now)" "role when the scan knocks the AP off and returns nothing"
    expect 0 "$(count_events "wpa join")" "no yield when the scan returns nothing"
    expect 2 "$(count_events "hostapd")" "hostapd restarted after the knock"
}

case_boot_scan_hang_moves_on() {
    : > "$D/scan_hangs"
    END_T=60
    run_child
    expect ap "$(role_now)" "role after boot scans that all hang"
    expect 1 "$(count_events "hostapd")" "hosting started once the hung boot scans timed out"
    expect 1 "$(count_events "scan 1 ap=down")" "the hung boot scan was issued"
    expect 1 "$(count_events "scan 2 ap=down")" "the hold scan was issued and timed out"
}

case_idle_scan_hang_restarts_hosting() {
    : > "$D/scan_hangs"
    run_child
    expect ap "$(role_now)" "role after an idle AP-down scan that hangs"
    expect 2 "$(count_events "hostapd")" "hosting restarted after the hung idle scan timed out"
    expect 1 "$(count_events "scan 3 ap=down")" "the idle scan ran with hostapd down and timed out"
}

case_hostapd_failure_is_retried_not_fatal() {
    : > "$D/hostapd_fails"
    END_T=60
    run_child
    expect none "$(role_now)" "role while hostapd keeps failing"
    expect yes "$([ "$(count_events "hostapd -B")" -ge 3 ] && echo yes || echo no)" "hosting tried again on every tick"
}

case_hostapd_recovers() {
    : > "$D/hostapd_fails"
    printf '40' > "$D/hostapd_heals_at"
    END_T=80
    run_child
    expect ap "$(role_now)" "role once hostapd starts again"
}

case_missing_interface_keeps_the_service_up() {
    : > "$D/no_interface"
    END_T=60
    run_child
    expect none "$(role_now)" "role with no wireless interface"
    expect 0 "$(count_events "hostapd -B")" "hostapd is not started on an interface that is not there"
}

case_restart_keeps_an_ap_with_stations() {
    : > "$D/ap"
    printf 'Station 02:00:00:00:00:09 (on wlan0)\n' > "$D/stations"
    scan_at 1 "$LOWER"
    run_child
    expect ap "$(role_now)" "role after a restart under an attached station"
    expect 0 "$(count_events "pkill hostapd")" "hostapd stays up under the attached station"
    expect 0 "$(count_events "hostapd -B")" "hostapd is not started a second time"
    expect 0 "$(count_events "scan ")" "no scan while the AP serves a station"
}

case_restart_with_an_empty_ap_elects_again() {
    : > "$D/ap"
    scan_at 1 "$LOWER"
    run_child
    expect sta "$(role_now)" "role after a restart with no station attached"
}

case_unreadable_station_list_keeps_the_ap() {
    : > "$D/dump_fails"
    scan_at 3 "$HIGHER"
    run_child
    expect ap "$(role_now)" "role while the station list cannot be read"
    expect 2 "$(count_events "scan ")" "the AP is not taken down to scan while the station list cannot be read"
}

case_one_failed_interface_query_keeps_the_ap() {
    : > "$D/info_fails_once"
    printf 'Station 02:00:00:00:00:09 (on wlan0)\n' > "$D/stations"
    run_child
    expect 1 "$(count_events "hostapd -B")" "one failed iw query does not restart the AP under a station"
}

scan_times() {
    awk '/^scan / { for (i = 1; i <= NF; i++) if ($i ~ /^t=/) { sub(/^t=/, "", $i); printf "%s%s", sep, $i; sep = " " } } END { print "" }' "$D/events"
}

case_empty_scans_back_off() {
    END_T=2300
    run_child
    expect ap "$(role_now)" "role while hosting alone"
    expect "0 1 91 271 631 1351 2251" "$(scan_times)" "scan times while alone: 90 s, then doubling to the 900 s cap"
}

case_clients_reset_the_back_off() {
    END_T=700
    printf '300 400\n' > "$D/stations_window"
    run_child
    expect ap "$(role_now)" "role after a station came and went"
    expect "0 1 91 271 481 661" "$(scan_times)" "a station resets the wait to 90 s"
}

case_role_change_resets_the_back_off() {
    END_T=1000
    scan_at 1 "$HIGHER"
    printf '30' > "$D/drop_at"
    run_child
    expect ap "$(role_now)" "role after the host vanished"
    expect 1 "$(count_events "wpa join $HIGHER")" "joined the boot host first"
}

run_case() {
    name=$1
    D="$ROOT/$name"
    mkdir -p "$D/run"
    printf '0' > "$D/scan_index"
    printf '0' > "$D/clock"
    printf '%s\n' "$OWN" > "$D/address"
    cp "$REPO_CONF" "$D/wpa_supplicant.conf"
    : > "$D/events"
    MAC_FILE="$D/address"
    ROLE_DIR="$D/run"
    CONF_DIR="$D"
    END_T=130
    CASE_FAILS=0
    export D MAC_FILE ROLE_DIR CONF_DIR END_T
    "$2"
    if [ -n "${AUTOAP_TEST_TRACE:-}" ]; then
        echo "--- $name"
        cat "$D/autoap.log"
    fi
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
run_case boot-join-carries-elected-bssid case_boot_join_carries_elected_bssid
run_case yield-join-carries-elected-bssid case_yield_join_carries_elected_bssid
run_case reconnect-without-visible-host-sends-no-join case_reconnect_without_visible_host_sends_no_join
run_case scan-empty-restarts-hosting case_scan_empty_restarts_hosting
run_case ticker-visible-only-with-ap-down-joins case_ticker_visible_only_with_ap_down_joins
run_case scan-empty-knocks-ap-restarts-hosting case_scan_empty_knocks_ap_restarts_hosting
run_case boot-scan-hang-moves-on case_boot_scan_hang_moves_on
run_case idle-scan-hang-restarts-hosting case_idle_scan_hang_restarts_hosting
run_case empty-scans-back-off case_empty_scans_back_off
run_case clients-reset-the-back-off case_clients_reset_the_back_off
run_case hostapd-failure-is-retried case_hostapd_failure_is_retried_not_fatal
run_case hostapd-recovers case_hostapd_recovers
run_case missing-interface-keeps-the-service-up case_missing_interface_keeps_the_service_up
run_case restart-keeps-an-ap-with-stations case_restart_keeps_an_ap_with_stations
run_case restart-with-an-empty-ap-elects-again case_restart_with_an_empty_ap_elects_again
run_case unreadable-station-list-keeps-the-ap case_unreadable_station_list_keeps_the_ap
run_case one-failed-interface-query-keeps-the-ap case_one_failed_interface_query_keeps_the_ap

rm -rf "$ROOT"
if [ "$FAILS" -eq 0 ]; then
    echo "ALL PASSED: $PASSES case(s)"
    exit 0
fi
echo "FAILED: $FAILS of $((PASSES + FAILS)) case(s)"
exit 1
