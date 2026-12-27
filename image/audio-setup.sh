#!/bin/sh
set -u
TABLE="${TABLE:-/etc/aloop-audio-setups.conf}"
CONF="${CONF:-/etc/aloop.conf}"
CHOICE_FILE="${CHOICE_FILE:-/etc/aloop-audio-setup}"
BOARD_FILE="${BOARD_FILE:-/etc/aloop-board}"
MEDIA_ROOT="${MEDIA_ROOT:-/media}"
BOOT_MEDIA_DIRS="${BOOT_MEDIA_DIRS:-$MEDIA_ROOT/mmcblk0p1 $MEDIA_ROOT/mmcblk1p1 $MEDIA_ROOT/sda1 $MEDIA_ROOT/mmcblk* $MEDIA_ROOT/sd* $MEDIA_ROOT/nvme*}"
RUN_DIR="${RUN_DIR:-/run/aloop}"
CARDS="${CARDS:-/proc/asound/cards}"
HAT_PRODUCT="${HAT_PRODUCT:-/proc/device-tree/hat/product}"
CARD_WAIT="${CARD_WAIT:-20}"
SETUP_ALOOP_CHOOSES=usb

log() { echo "[audio-setup] $*" >&2; }

field() { printf '%s\n' "$1" | cut -d'|' -f"$2"; }

row_named() {
    awk -F'|' -v n="$1" 'NR > 1 && $1 == n { print; exit }' "$TABLE"
}

row_of_hat() {
    awk -F'|' -v p="$1" 'NR > 1 && $6 != "-" {
        n = split($6, names, ",")
        for (i = 1; i <= n; i++) if (names[i] != "" && names[i] == p) { print; exit }
    }' "$TABLE"
}

row_suits_board() {
    case ",$(field "$1" 2)," in
        *",$2,"*) return 0 ;;
    esac
    return 1
}

config_lines() {
    _overlays=$(field "$1" 3)
    _params=$(field "$1" 4)
    if [ "$_params" != "-" ]; then
        printf '%s\n' "$_params" | tr ';' '\n' | sed '/^$/d; s/^/dtparam=/'
    fi
    if [ "$_overlays" != "-" ]; then
        printf '%s\n' "$_overlays" | tr ';' '\n' | sed '/^$/d; s/^/dtoverlay=/'
    fi
}

boot_media() {
    for _d in $BOOT_MEDIA_DIRS; do
        if [ -f "$_d/audio-setup.txt" ]; then
            echo "$_d"
            return 0
        fi
    done
    return 1
}

image_media() {
    for _d in $BOOT_MEDIA_DIRS; do
        if [ -f "$_d/aloop.apkovl.tar.gz" ] || [ -f "$_d/audio-setup.txt" ]; then
            echo "$_d"
            return 0
        fi
    done
    return 1
}

chosen_name() {
    _media="$1"
    _name=""
    [ -n "$_media" ] && _name=$(tr -d ' \t\r\357\273\277' < "$_media/audio-setup.txt" | tr 'A-Z' 'a-z' | sed -n '/./{p;q}')
    [ -n "$_name" ] || _name=$(sed -n '/./{p;q}' "$CHOICE_FILE" 2>/dev/null)
    echo "${_name:-auto}"
}

hat_product() {
    [ -r "$HAT_PRODUCT" ] && tr -d '\000' < "$HAT_PRODUCT" | sed 's/[[:space:]]*$//'
}

resolve_row() {
    if [ "$1" = auto ]; then
        _hat=$(hat_product)
        if [ -n "$_hat" ]; then
            _row=$(row_of_hat "$_hat")
            if [ -n "$_row" ]; then
                log "auto: HAT '$_hat' is setup $(field "$_row" 1)"
                echo "$_row"
                return 0
            fi
            log "auto: HAT '$_hat' is not in the table"
        fi
        return 0
    fi
    row_named "$1"
}

build_default_name() {
    sed -n '/./{p;q}' "$CHOICE_FILE" 2>/dev/null
}

fallback_row() {
    _board="$1"
    for _candidate in "$(build_default_name)" usb; do
        [ -n "$_candidate" ] && [ "$_candidate" != auto ] || continue
        _r=$(row_named "$_candidate")
        [ -n "$_r" ] || continue
        if [ -z "$_board" ] || row_suits_board "$_r" "$_board"; then
            echo "$_r"
            return 0
        fi
    done
    return 1
}

sync_boot_overlays() {
    _media="$1"; _row="$2"
    [ -n "$_media" ] || return 1
    [ -f "$_media/config.txt" ] || return 1
    _want=$(config_lines "$_row")
    _have=$(cat "$_media/audio.txt" 2>/dev/null)
    [ "$_want" = "$_have" ] && return 1
    _remounted=""
    if [ ! -w "$_media" ]; then
        mount -o remount,rw "$_media" || { log "cannot write $_media: audio.txt left as it is"; return 1; }
        _remounted=1
    fi
    if [ -n "$_want" ]; then printf '%s\n' "$_want" > "$_media/audio.txt.new"; else : > "$_media/audio.txt.new"; fi
    _wrote=""
    [ "$(cat "$_media/audio.txt.new" 2>/dev/null)" = "$_want" ] && mv "$_media/audio.txt.new" "$_media/audio.txt" && _wrote=1
    [ -n "$_wrote" ] || rm -f "$_media/audio.txt.new"
    sync
    [ -z "$_remounted" ] || mount -o remount,ro "$_media" 2>/dev/null
    [ -n "$_wrote" ] || { log "$_media takes no write (full or damaged card): audio.txt left as it is, no reboot"; return 1; }
    log "setup $(field "$_row" 1): wrote $_media/audio.txt, rebooting once so the firmware loads its overlay"
    return 0
}

point_aloop_at_card() {
    _card=$(field "$1" 5)
    [ "$_card" = "-" ] && return 0
    [ "$(field "$1" 1)" = "$SETUP_ALOOP_CHOOSES" ] && return 0
    [ -w "$CONF" ] || return 0
    if grep -q '^[[:space:]]*instrument_device_match[[:space:]]*=' "$CONF"; then
        sed -i "s|^[[:space:]]*instrument_device_match[[:space:]]*=.*|instrument_device_match = $_card|" "$CONF"
    elif grep -q '^\[audio\]' "$CONF"; then
        sed -i "/^\[audio\]/a instrument_device_match = $_card" "$CONF"
    else
        printf '\n[audio]\ninstrument_device_match = %s\n' "$_card" >> "$CONF"
    fi
    log "aloop opens the card matching '$_card'"
}

card_index() {
    awk -v names="$1" '
        /^ *[0-9]+ \[/ {
            n = split(names, want, ",")
            for (i = 1; i <= n; i++) if (want[i] != "" && index($0, want[i])) { print $1; exit }
        }' "$CARDS" 2>/dev/null
}

apply_mixer() {
    _row="$1"
    _mixer=$(field "$_row" 11)
    _card=$(field "$_row" 5)
    [ "$_mixer" = "-" ] && return 0
    [ "$_card" = "-" ] && return 0
    command -v amixer >/dev/null 2>&1 || { log "no amixer in the image: mixer of $(field "$_row" 1) not set"; return 1; }
    _waited=0
    _index=$(card_index "$_card")
    while [ -z "$_index" ] && [ "$_waited" -lt "$CARD_WAIT" ]; do
        sleep 1
        _waited=$((_waited + 1))
        _index=$(card_index "$_card")
    done
    if [ -z "$_index" ]; then
        log "no card matching '$_card' after ${CARD_WAIT} s: mixer not set (is the overlay loaded?)"
        return 1
    fi
    _set=0; _failed=0
    _rest="$_mixer"
    while [ -n "$_rest" ]; do
        _pair="${_rest%%;*}"
        if [ "$_pair" = "$_rest" ]; then _rest=""; else _rest="${_rest#*;}"; fi
        [ -n "$_pair" ] || continue
        _ctl="${_pair%%=*}"
        _val="${_pair#*=}"
        if amixer -q -c "$_index" cset name="$_ctl" "$_val" >/dev/null 2>&1; then
            _set=$((_set + 1))
        else
            _failed=$((_failed + 1))
            log "card $_index: '$_ctl' = '$_val' refused"
        fi
    done
    log "card $_index mixer: $_set controls set, $_failed refused"
    [ "$_failed" -eq 0 ]
}

publish_row() {
    mkdir -p "$RUN_DIR" 2>/dev/null
    {
        printf 'name=%s\n' "$(field "$1" 1)"
        printf 'card=%s\n' "$(field "$1" 5)"
        printf 'capture=%s\n' "$(field "$1" 7)"
        printf 'playback=%s\n' "$(field "$1" 8)"
        printf 'formats=%s\n' "$(field "$1" 9)"
        printf 'rates=%s\n' "$(field "$1" 10)"
    } > "$RUN_DIR/audio-setup.tmp" && mv "$RUN_DIR/audio-setup.tmp" "$RUN_DIR/audio-setup"
}

prepare() {
    _board=$(cat "$BOARD_FILE" 2>/dev/null)
    _media=$(boot_media)
    _name=$(chosen_name "$_media")
    _row=$(resolve_row "$_name")
    if [ -z "$_row" ]; then
        _row=$(fallback_row "$_board")
        log "setup '$_name' has no row in $TABLE: using $(field "$_row" 1)"
    elif [ -n "$_board" ] && ! row_suits_board "$_row" "$_board"; then
        _unsuited=$(field "$_row" 1)
        _row=$(fallback_row "$_board")
        log "setup $_unsuited is not made for $_board: using $(field "$_row" 1)"
    fi
    [ -n "$_row" ] || { log "no row in $TABLE suits $_board"; return 1; }
    if sync_boot_overlays "$_media" "$_row"; then
        ${REBOOT:-reboot}
        return 0
    fi
    publish_row "$_row"
    point_aloop_at_card "$_row"
    printf '%s\n' "$_row" > "$RUN_DIR/audio-setup.row"
}

case "${1:-prepare}" in
    prepare) prepare ;;
    mixer) [ -f "$RUN_DIR/audio-setup.row" ] && apply_mixer "$(cat "$RUN_DIR/audio-setup.row")" ;;
    media) image_media ;;
    config-lines) _row=$(row_named "${2:?setup name}") && [ -n "$_row" ] && config_lines "$_row" ;;
    card) _row=$(row_named "${2:?setup name}") && [ -n "$_row" ] && field "$_row" 5 ;;
    suits) _row=$(row_named "${2:?setup name}") && [ -n "$_row" ] && row_suits_board "$_row" "${3:?board}" ;;
    *) echo "usage: audio-setup.sh [prepare|mixer|media|config-lines <name>|card <name>|suits <name> <board>]" >&2; exit 2 ;;
esac
