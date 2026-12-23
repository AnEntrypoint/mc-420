#!/bin/sh
set -u
[ $# -eq 5 ] || { echo "usage: test/portal/sounding-guest.sh <aloop> <aloop-portal> <node> <out-dir> <none|portal|slow>"; exit 2; }
REPO=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
ALOOP=$1; PORTAL=$2; NODE=$3; OUT=$4; FAULT=$5
sounding() {
    ip link set dev lo up
    modprobe snd-aloop enable=1,1 index=0,1 id=LoopA,LoopB pcm_substreams=1 || return 3
    modprobe snd-virmidi index=2 midi_devs=2 || return 3
    modprobe snd-seq || return 3
    cat /proc/asound/cards
    mkdir -p /tmp/etc-upper /tmp/etc-work /tmp/media/aloop-portal /run/aloop
    mount -t overlay -o lowerdir=/etc,upperdir=/tmp/etc-upper,workdir=/tmp/etc-work overlay /etc || return 3
    aconnect -l
    aconnect "$(client_of 2-1):0" "$(client_of 2-0):0" || return 3
    sed -e 's/^instrument_device = .*/instrument_device = hw:LoopA,0/' -e 's/^audio_device = .*/audio_device = none_here/' -e '/^ *iface_wait_sec/d' -e '/^ *instrument_periods/d' "$REPO/config/aloop.conf" > /etc/aloop.conf
    printf '\niface_wait_sec = 0\ninstrument_periods = 5\nhome_fx = 2\nuser_fx = 3\n' >> /etc/aloop.conf
    grep -qx 'iface_wait_sec = 0' /etc/aloop.conf || { echo "the test's settings did not reach /etc/aloop.conf"; return 3; }
    cp "$REPO/config/controls.conf" /etc/aloop-controls.conf
    echo usb > /tmp/media/audio-setup.txt
    TOKEN=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
    printf 'aa11\t%s\tTest\n' "$TOKEN" > /tmp/media/aloop-portal/access.conf
    arecord -q -D hw:LoopA,1,0 -t raw -f S16_LE -r 48000 -c 2 /dev/null > "$OUT/sink.log" 2>&1 &
    aplay -q -D hw:LoopA,1,0 -t raw -f S16_LE -r 48000 -c 2 /dev/zero > "$OUT/feeder.log" 2>&1 &
    HOME=/tmp "$ALOOP" --config /etc/aloop.conf > "$OUT/aloop.log" 2>&1 &
    "$PORTAL" --port 18420 --etc /etc --run /run/aloop --web "$OUT/web" --media /tmp/media > "$OUT/portal.log" 2>&1 &
    sleep 8
    timeout 200 "$NODE" "$REPO/test/portal/instrument.mjs" 18420 "$TOKEN" /dev/snd/midiC2D1 "$FAULT"
}
client_of() { aconnect -l | sed -n "s/^client \([0-9]*\): 'Virtual Raw MIDI $1'.*/\1/p"; }
{
    sounding
    echo $? > "$OUT/exit"
} > "$OUT/guest.log" 2>&1
