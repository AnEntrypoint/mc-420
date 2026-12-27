#!/bin/sh
set -eu
IFACE="${IFACE:-wlan0}"
CONF_DIR="${CONF_DIR:-/etc/aloop-net}"
MAC_FILE="${MAC_FILE:-/sys/class/net/$IFACE/address}"
ROLE_DIR="${ROLE_DIR:-/run/aloop}"
AP_IP="192.168.4.1/24"
MESH_SSID="${MESH_SSID:-ticker}"
SCAN_INTERVAL="${SCAN_INTERVAL:-15}"
STA_RETRY_LIMIT="${STA_RETRY_LIMIT:-6}"
ASSOC_WAIT="${ASSOC_WAIT:-12}"
HOLD_MAX="${HOLD_MAX:-6}"
AP_SCAN_IDLE="${AP_SCAN_IDLE:-90}"
AP_SCAN_IDLE_MAX="${AP_SCAN_IDLE_MAX:-900}"
SCAN_TIMEOUT="${SCAN_TIMEOUT:-20}"

NL='
'

log() { echo "[autoap] $*"; }

own_mac() {
    cat "$MAC_FILE" 2>/dev/null || echo ""
}

mac_key() {
    echo "$1" | tr 'A-F' 'a-f' | tr -d ':-'
}

scan_mesh_bssid() {
    timeout -s KILL "$SCAN_TIMEOUT" iw dev "$IFACE" scan 2>/dev/null | awk -v want="$MESH_SSID" -v own="$MACKEY" '
        /^BSS /        { bss = $2; sub(/\(.*/, "", bss) }
        /^[ \t]*SSID: / { $1 = ""; sub(/^[ \t]+/, ""); key = tolower(bss); gsub(/[:-]/, "", key); if ($0 == want && bss != "" && key != own) print bss }
    ' | tr 'A-F' 'a-f' | sort | head -n1
}

stop_hostapd() {
    pkill hostapd 2>/dev/null || true
    _waited=0
    while pgrep hostapd >/dev/null 2>&1 && [ "$_waited" -lt 20 ]; do
        sleep 1
        _waited=$((_waited + 1))
    done
}

scan_with_ap_down() {
    stop_hostapd
    ip link set "$IFACE" down 2>/dev/null || true
    iw dev "$IFACE" set type managed 2>/dev/null || true
    ip link set "$IFACE" up 2>/dev/null || true
    scan_mesh_bssid
}

sta_associated() {
    case "$(iw dev "$IFACE" link 2>/dev/null)" in
        *"Connected to"*) return 0 ;;
    esac
    return 1
}

has_ip() {
    case "$(ip -4 addr show dev "$IFACE" 2>/dev/null)" in
        *"inet "*) return 0 ;;
    esac
    return 1
}

write_role_state() {
    mkdir -p "$ROLE_DIR" 2>/dev/null
    printf '%s' "$1" > "$ROLE_DIR/wifi_role.tmp" 2>/dev/null && \
        mv "$ROLE_DIR/wifi_role.tmp" "$ROLE_DIR/wifi_role" 2>/dev/null
}

write_join_conf() {
    mkdir -p "$ROLE_DIR" 2>/dev/null
    while IFS= read -r line || [ -n "$line" ]; do
        printf '%s\n' "$line"
        case "$line" in
            network=*) printf '    bssid=%s\n' "$1" ;;
        esac
    done < "$CONF_DIR/wpa_supplicant.conf" > "$ROLE_DIR/wpa_supplicant.conf"
}

join_sta() {
    join_bssid="$1"
    if [ -z "$join_bssid" ]; then
        log "join refused: no elected bssid"
        return 1
    fi
    if ! write_join_conf "$join_bssid"; then
        log "join refused: cannot write $ROLE_DIR/wpa_supplicant.conf"
        return 1
    fi
    pkill dnsmasq 2>/dev/null || true
    pkill hostapd 2>/dev/null || true
    pkill wpa_supplicant 2>/dev/null || true
    ip addr flush dev "$IFACE" 2>/dev/null || true
    ip link set "$IFACE" up 2>/dev/null || true
    iw dev "$IFACE" set power_save off 2>/dev/null || true
    wpa_supplicant -B -i "$IFACE" -c "$ROLE_DIR/wpa_supplicant.conf" >/dev/null 2>&1 || true
    waited=0
    while [ "$waited" -lt "$ASSOC_WAIT" ]; do
        if sta_associated; then
            if udhcpc -i "$IFACE" -n -q >/dev/null 2>&1 || has_ip; then
                add_mesh_route
                write_role_state sta
                return 0
            fi
        fi
        sleep 1
        waited=$((waited + 1))
    done
    return 1
}

start_ap() {
    log "hosting mesh AP '$MESH_SSID' at $AP_IP"
    pkill wpa_supplicant 2>/dev/null || true
    pkill dnsmasq 2>/dev/null || true
    stop_hostapd
    ip addr flush dev "$IFACE" 2>/dev/null || true
    if ! ip addr add "$AP_IP" dev "$IFACE" || ! ip link set "$IFACE" up; then
        log "$IFACE cannot carry $AP_IP -- no mesh AP is being hosted, trying again in ${SCAN_INTERVAL}s"
        write_role_state none
        return 1
    fi
    iw dev "$IFACE" set power_save off 2>/dev/null || true
    if ! hostapd -B "$CONF_DIR/hostapd.conf"; then
        log "hostapd failed to start on $IFACE -- no mesh AP is being hosted"
        write_role_state none
        return 1
    fi
    add_mesh_route
    write_role_state ap
    if ! dnsmasq -C "$CONF_DIR/dnsmasq.conf"; then
        log "dnsmasq failed to start -- peers can associate but will get no lease"
    fi
}

stop_ap() {
    pkill dnsmasq 2>/dev/null || true
    pkill hostapd 2>/dev/null || true
    ip addr flush dev "$IFACE" 2>/dev/null || true
    write_role_state none
}

add_mesh_route() {
    ip route replace 224.0.0.0/4 dev "$IFACE" 2>/dev/null || true
}

ap_has_clients() {
    _stations="$(iw dev "$IFACE" station dump 2>/dev/null)" || return 0
    [ -n "$_stations" ]
}

ap_up() {
    case "$(iw dev "$IFACE" info 2>/dev/null)$NL" in
        *"type AP$NL"*) return 0 ;;
    esac
    return 1
}

ap_stays_up() {
    ap_up && return 0
    sleep 1
    ap_up
}

serving_stations() {
    pgrep hostapd >/dev/null 2>&1 && ap_up && ap_has_clients
}

reset_ap_scan_backoff() {
    ap_scan_wait="$AP_SCAN_IDLE"
}

back_off_ap_scan() {
    ap_scan_wait=$((ap_scan_wait * 2))
    if [ "$ap_scan_wait" -gt "$AP_SCAN_IDLE_MAX" ]; then
        ap_scan_wait="$AP_SCAN_IDLE_MAX"
    fi
}

startup() {
    state=""
    if serving_stations; then
        log "'$MESH_SSID' is already hosted here with stations attached -- keeping it up"
        add_mesh_route
        write_role_state ap
        pgrep dnsmasq >/dev/null 2>&1 || dnsmasq -C "$CONF_DIR/dnsmasq.conf" || log "dnsmasq failed to start -- new stations get no lease"
        state="AP"
        return 0
    fi
    peer_bssid="$(scan_mesh_bssid)"
    if [ -n "$peer_bssid" ]; then
        log "'$MESH_SSID' host $peer_bssid present at boot — joining as STA"
        if join_sta "$peer_bssid"; then
            log "joined '$MESH_SSID' host $peer_bssid as STA"
            state="STA"
        else
            log "join failed — hosting instead"
            start_ap || true
            state="AP"
        fi
        return 0
    fi
    rank_hex="$(echo "$MACKEY" | tail -c 7)"
    rank="$(printf '%d' "0x${rank_hex:-0}" 2>/dev/null || echo 0)"
    hold=$(( rank * HOLD_MAX / 16777215 ))
    log "no '$MESH_SSID' — MAC-ordered host hold ${hold}s (rank=$rank)"
    waited=0
    while [ "$waited" -lt "$hold" ]; do
        sleep 1
        waited=$((waited + 1))
        peer_bssid="$(scan_mesh_bssid)"
        if [ -n "$peer_bssid" ]; then
            log "'$MESH_SSID' host $peer_bssid appeared during hold — joining as STA"
            if join_sta "$peer_bssid"; then
                log "joined '$MESH_SSID' host $peer_bssid as STA"
                state="STA"
                return 0
            fi
            log "join attempt failed — continuing hold"
        fi
    done
    log "hold expired, no '$MESH_SSID' — hosting AP"
    start_ap || true
    state="AP"
}

tick() {
    ip route get 224.76.78.75 >/dev/null 2>&1 || add_mesh_route
    case "$state" in
        STA)
            if sta_associated && has_ip; then
                retries=0
                return 0
            fi
            retries=$((retries + 1))
            log "STA link down ($retries/$STA_RETRY_LIMIT) — reconnecting"
            target="$(scan_mesh_bssid)"
            if [ -n "$target" ] && join_sta "$target"; then
                log "STA reconnected to host $target"
                retries=0
            elif [ "$retries" -ge "$STA_RETRY_LIMIT" ]; then
                log "host gone after $retries attempts — taking over as AP"
                start_ap || true
                state="AP"
                retries=0
                idle=0
                reset_ap_scan_backoff
            fi
            ;;
        AP)
            if ! ap_stays_up; then
                log "AP not up on $IFACE -- restarting hostapd"
                start_ap || true
                idle=0
                return 0
            fi
            if ap_has_clients; then
                idle=0
                reset_ap_scan_backoff
                return 0
            fi
            idle=$((idle + SCAN_INTERVAL))
            if [ "$idle" -lt "$ap_scan_wait" ]; then
                return 0
            fi
            other="$(scan_with_ap_down)"
            idle=0
            if [ -z "$other" ]; then
                back_off_ap_scan
                log "no '$MESH_SSID' host seen in the AP-down scan -- restarting hostapd, next scan after ${ap_scan_wait}s alone"
                start_ap || true
                return 0
            fi
            reset_ap_scan_backoff
            log "'$MESH_SSID' host $other seen with no stations attached — yielding AP and joining it"
            stop_ap
            if join_sta "$other"; then
                log "joined '$MESH_SSID' host $other as STA"
                state="STA"
                retries=0
            else
                log "yield join failed — resuming AP"
                start_ap || true
            fi
            ;;
    esac
    return 0
}

init() {
    ip link set "$IFACE" up 2>/dev/null || true
    MAC="$(own_mac)"
    MACKEY="$(mac_key "$MAC")"
    retries=0
    idle=0
    reset_ap_scan_backoff
    log "interface $IFACE mac=$MAC mesh_ssid=$MESH_SSID"
}

init
startup
while true; do
    sleep "$SCAN_INTERVAL"
    tick
done
