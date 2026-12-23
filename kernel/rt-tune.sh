#!/bin/sh

set -eu
log() { echo "[rt-tune] $*"; }

CORES=$(sed 's/.*[-,]//' /sys/devices/system/cpu/present 2>/dev/null)
CORES=$(( ${CORES:-0} + 1 ))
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

USB_HOST_IRQS='dwc2|xhci|ehci|ohci|musb'
BLUETOOTH_UART_IRQS='uart-pl011|ttyS[0-9]'
NETWORK_AND_STORAGE_IRQS='brcmfmac|rtl8723bs|mmc|eth|wlan|genet|macb'
USB_HOST_IRQ_PRIORITY=90
NETWORK_CORE=$CONTROL_CORE
[ "$CORES" -ge 4 ] && NETWORK_CORE=0

steer_irqs() {
    pattern="$1"; core="$2"; what="$3"
    mask=$(printf '%x' $((1 << core)))
    steered=0
    refused=0
    for n in $(awk -v want="$pattern" '$0 ~ want {sub(":","",$1); print $1}' /proc/interrupts 2>/dev/null); do
        if echo "$mask" 2>/dev/null > "/proc/irq/$n/smp_affinity"; then
            steered=$((steered + 1))
        else
            refused=$((refused + 1))
        fi
    done
    log "$what IRQ affinity to core $core (mask $mask): $steered accepted, $refused refused by the interrupt controller"
}

raise_controller_irq_threads() {
    command -v chrt >/dev/null 2>&1 || { log "WARNING: no chrt on this image: the USB host and Bluetooth UART IRQ threads stay at the kernel's 50"; return; }
    raised=0
    for task in /proc/[0-9]*; do
        comm=$(cat "$task/comm" 2>/dev/null) || continue
        case "$comm" in
            irq/*)
                echo "${comm#irq/}" | grep -Eq "$USB_HOST_IRQS|$BLUETOOTH_UART_IRQS" || continue
                chrt -f -p "$USB_HOST_IRQ_PRIORITY" "${task#/proc/}" 2>/dev/null && raised=$((raised + 1))
                ;;
        esac
    done
    log "USB host and Bluetooth UART IRQ threads -> SCHED_FIFO $USB_HOST_IRQ_PRIORITY (under audio 95, over MIDI 40/41 and the other IRQ threads at 50): $raised"
}

steer_irqs "$USB_HOST_IRQS" "$CONTROL_CORE" "USB host"
steer_irqs "$BLUETOOTH_UART_IRQS" "$CONTROL_CORE" "Bluetooth UART"
steer_irqs "$NETWORK_AND_STORAGE_IRQS" "$NETWORK_CORE" "network and storage"
raise_controller_irq_threads

echo 1000000 > /proc/sys/kernel/sched_rt_period_us 2>/dev/null || true
echo 950000 > /proc/sys/kernel/sched_rt_runtime_us 2>/dev/null \
    && log "sched_rt_runtime_us -> 950000 of 1000000 (an overloaded RT thread drops audio instead of freezing the box)" \
    || log "WARNING: could not set sched_rt_runtime_us"

ulimit -r 95 2>/dev/null || true
ulimit -l unlimited 2>/dev/null || true

log "RT tuning applied. aloop audio threads will run SCHED_FIFO pinned to cores: $AUDIO_CORES"
