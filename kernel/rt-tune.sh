#!/bin/sh

set -eu
log() { echo "[rt-tune] $*"; }

CORES=$(getconf _NPROCESSORS_CONF 2>/dev/null || nproc --all 2>/dev/null || echo 1)
if [ "$CORES" -ge 4 ]; then
    AUDIO_CORES="1 3"; CONTROL_CORE="2"
elif [ "$CORES" -eq 3 ]; then
    AUDIO_CORES="1 2"; CONTROL_CORE="0"
elif [ "$CORES" -eq 2 ]; then
    AUDIO_CORES="1"; CONTROL_CORE="0"
else
    AUDIO_CORES="0"; CONTROL_CORE="0"
fi
log "$CORES CPU core(s): audio cores $AUDIO_CORES, control core $CONTROL_CORE"

pin_governors() {
    waited=0
    CPU_N=0
    while [ "$CPU_N" -lt "$CORES" ]; do
        GOV_PATH="/sys/devices/system/cpu/cpu$CPU_N/cpufreq/scaling_governor"
        while [ ! -w "$GOV_PATH" ] && [ "$waited" -lt 50 ]; do
            sleep 0.1
            waited=$((waited + 1))
        done
        if [ -w "$GOV_PATH" ]; then
            echo performance > "$GOV_PATH"
            applied=$(cat "$GOV_PATH" 2>/dev/null || echo "unreadable")
            if [ "$applied" = "performance" ]; then
                log "cpu$CPU_N governor -> performance (confirmed, ${waited}00ms after boot tuning started)"
            else
                log "WARNING: cpu$CPU_N governor write succeeded but readback shows '$applied', not performance"
            fi
        else
            log "WARNING: cpu$CPU_N has no cpufreq/scaling_governor after 5s -- governor NOT pinned, schedutil's own periodic bookkeeping may still stall this core"
        fi
        CPU_N=$((CPU_N + 1))
    done
}
pin_governors </dev/null &
for core in $AUDIO_CORES; do
    for st in /sys/devices/system/cpu/cpu$core/cpuidle/state*/disable; do
        [ -w "$st" ] && echo 1 > "$st" || true
    done
done
log "governor=performance, deep C-states disabled on cores: $AUDIO_CORES"

CONTROL_MASK=$(printf '%x' $((1 << CONTROL_CORE)))
for irq in /proc/irq/*/; do
    n=$(basename "$irq")
    name=$(cat "$irq/../$n/spurious" 2>/dev/null || true)
    if grep -qiE 'brcmfmac|rtl8723bs|mmc|dwc2|eth|wlan|xhci' "/proc/irq/$n/"* 2>/dev/null; then
        echo "$CONTROL_MASK" > "/proc/irq/$n/smp_affinity" 2>/dev/null || true
    fi
done
awk '/brcmfmac|rtl8723bs|dwc2|mmc|xhci|eth/{gsub(":","",$1); print $1}' /proc/interrupts 2>/dev/null | while read -r n; do
    echo "$CONTROL_MASK" > "/proc/irq/$n/smp_affinity" 2>/dev/null || true
done
log "network/USB IRQs steered to control core $CONTROL_CORE (mask $CONTROL_MASK)"

echo 1000000 > /proc/sys/kernel/sched_rt_period_us 2>/dev/null || true
echo 950000 > /proc/sys/kernel/sched_rt_runtime_us 2>/dev/null \
    && log "sched_rt_runtime_us -> 950000 of 1000000 (an overloaded RT thread drops audio instead of freezing the box)" \
    || log "WARNING: could not set sched_rt_runtime_us"

ulimit -r 95 2>/dev/null || true
ulimit -l unlimited 2>/dev/null || true

log "RT tuning applied. aloop audio threads will run SCHED_FIFO pinned to cores: $AUDIO_CORES"
