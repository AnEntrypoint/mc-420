#!/bin/sh
set -u
WIFI="${WIFI:-wlan0}"
WIRED="${WIRED:-eth0}"
CONF="${CONF:-/etc/aloop.conf}"
RUN_DIR="${RUN_DIR:-/run/aloop}"
STATUS="${STATUS:-$RUN_DIR/status.json}"
WAKE="${WAKE:-$RUN_DIR/radio-wake}"
ALWAYS_ON="${ALWAYS_ON:-$RUN_DIR/wifi-always-on}"
CMDLINE="${CMDLINE:-/proc/cmdline}"
POLL="${POLL:-5}"
SYS_NET="${SYS_NET:-/sys/class/net}"
SYS_RFKILL="${SYS_RFKILL:-/sys/class/rfkill}"
WAKE_POLL="${WAKE_POLL:-2}"

log() { echo "[net-idle] $*"; }

conf_value() {
    _v=$(sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*\([0-9][0-9]*\).*/\1/p" "$CONF" 2>/dev/null | tail -n 1)
    echo "${_v:-$2}"
}

RADIO_IDLE=$(conf_value radio_idle_seconds 300)
WIRED_WAIT=$(conf_value wired_carrier_seconds 30)
WIRED_BACK=$(conf_value wired_back_seconds 30)
WIRED_BACK_AT_MOST=120
RADIO_UNLOAD=$(conf_value radio_unload 1)

netbooted() {
    case " $(cat "$CMDLINE" 2>/dev/null) " in
        *" ip="*) return 0 ;;
    esac
    return 1
}

carrier() { [ "$(cat "$SYS_NET/$1/carrier" 2>/dev/null)" = 1 ]; }

wired_power_down_without_cable() {
    [ -e "$SYS_NET/$WIRED" ] || return 0
    if netbooted; then
        log "$WIRED carries the netboot: left up"
        return 0
    fi
    ip link set "$WIRED" up 2>/dev/null || return 0
    _waited=0
    while [ "$_waited" -lt "$WIRED_WAIT" ]; do
        carrier "$WIRED" && { log "$WIRED has a cable: left up"; return 0; }
        sleep 1
        _waited=$((_waited + 1))
    done
    ip link set "$WIRED" down 2>/dev/null
    log "$WIRED had no cable for ${WIRED_WAIT} s: down, its PHY powered off"
}

wired_kept_up() {
    [ -e "$SYS_NET/$WIRED" ] && netbooted && [ "$WIRED_BACK" -gt 0 ] || return 0
    _lost=0
    _after=$WIRED_BACK
    while :; do
        sleep "$POLL"
        if carrier "$WIRED"; then
            _lost=0
            _after=$WIRED_BACK
            continue
        fi
        _lost=$((_lost + POLL))
        [ "$_lost" -ge "$_after" ] || continue
        ip link set "$WIRED" down 2>/dev/null
        ip link set "$WIRED" up 2>/dev/null
        log "$WIRED carries the netboot and had no carrier for ${_lost} s: put up again"
        _lost=0
        _after=$((_after * 2))
        [ "$_after" -le "$WIRED_BACK_AT_MOST" ] || _after=$WIRED_BACK_AT_MOST
    done
}

link_peers() {
    _p=$(sed -n 's/.*"peers":\([0-9][0-9]*\).*/\1/p' "$STATUS" 2>/dev/null)
    echo "${_p:-0}"
}

serving_an_ap() {
    iw dev "$WIFI" info 2>/dev/null | grep -q '^[[:space:]]*type AP$'
}

radio_in_use() {
    [ "$(link_peers)" -gt 0 ] && return 0
    serving_an_ap && [ -n "$(iw dev "$WIFI" station dump 2>/dev/null)" ]
}

radio_module() {
    _m=$(readlink "$SYS_NET/$WIFI/device/driver/module" 2>/dev/null)
    [ -n "$_m" ] && basename "$_m"
}

rfkill_wlan() {
    for _r in $SYS_RFKILL/rfkill*; do
        [ "$(cat "$_r/type" 2>/dev/null)" = wlan ] && echo "$1" > "$_r/soft" 2>/dev/null
    done
}

write_role() {
    mkdir -p "$RUN_DIR" 2>/dev/null
    printf '%s' "$1" > "$RUN_DIR/wifi_role.tmp" 2>/dev/null && mv "$RUN_DIR/wifi_role.tmp" "$RUN_DIR/wifi_role"
}

radio_off() {
    module=$(radio_module)
    holders=$(ls "$SYS_NET/$WIFI/device/driver/module/holders" 2>/dev/null)
    rc-service autoap stop >/dev/null 2>&1
    pkill hostapd 2>/dev/null
    pkill dnsmasq 2>/dev/null
    pkill wpa_supplicant 2>/dev/null
    ip addr flush dev "$WIFI" 2>/dev/null
    ip link set "$WIFI" down 2>/dev/null
    rfkill_wlan 1
    if [ "$RADIO_UNLOAD" = 1 ] && [ -n "$module" ]; then
        printf '%s' "$module" > "$RUN_DIR/radio-module" 2>/dev/null
        for _holder in $holders; do
            modprobe -r "$_holder" 2>/dev/null
        done
        modprobe -r "$module" 2>/dev/null
        if [ -e "$SYS_NET/$WIFI" ]; then
            log "radio driver $module could not be unloaded"
        else
            log "radio driver $module unloaded"
        fi
    fi
    write_role off
    rm -f "$WAKE"
    log "no Link peer and no station for ${RADIO_IDLE} s: radio off until the wake gesture"
}

radio_on() {
    [ -n "${module:-}" ] || module=$(cat "$RUN_DIR/radio-module" 2>/dev/null)
    [ -n "${module:-}" ] && modprobe "$module" 2>/dev/null
    _waited=0
    while [ ! -e "$SYS_NET/$WIFI" ] && [ "$_waited" -lt 10 ]; do
        sleep 1
        _waited=$((_waited + 1))
    done
    rfkill_wlan 0
    rc-service autoap start >/dev/null 2>&1
    log "wake: radio on, autoap started"
}

wait_for_wake() {
    while [ ! -e "$WAKE" ] && [ ! -e "$ALWAYS_ON" ]; do sleep "$WAKE_POLL"; done
    rm -f "$WAKE"
}

radio_left_off() {
    [ "$(cat "$RUN_DIR/wifi_role" 2>/dev/null)" = off ]
}

stay_idle() {
    while :; do sleep 3600; done
}

watch_radio() {
    [ "$RADIO_IDLE" -gt 0 ] || { log "radio_idle_seconds = 0: the radio stays on"; return 0; }
    if radio_left_off; then
        log "the radio was off when this watcher last ran: waiting for the wake gesture"
        wait_for_wake
        radio_on
    fi
    [ -e "$SYS_NET/$WIFI" ] || { log "no $WIFI: nothing to switch"; return 0; }
    idle=0
    while :; do
        sleep "$POLL"
        if [ -e "$WAKE" ]; then
            rm -f "$WAKE"
            idle=0
        fi
        if [ -e "$ALWAYS_ON" ]; then
            idle=0
            continue
        fi
        if radio_in_use; then
            idle=0
            continue
        fi
        idle=$((idle + POLL))
        [ "$idle" -lt "$RADIO_IDLE" ] && continue
        radio_off
        wait_for_wake
        radio_on
        idle=0
    done
}

case "${1:-run}" in
    run)
        wired_power_down_without_cable &
        wired_kept_up &
        watch_radio
        stay_idle
        ;;
    wake)
        mkdir -p "$RUN_DIR" && : > "$WAKE"
        [ -e "$SYS_NET/$WIRED" ] && ! netbooted && ip link set "$WIRED" up 2>/dev/null
        ;;
    *) echo "usage: net-idle.sh [run|wake]" >&2; exit 2 ;;
esac
