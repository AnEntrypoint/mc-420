SECONDS_TOTAL=${1:-20}
PORT=${2:-1-1.3}
OUT=${3:-/tmp/usbt}
T=/sys/kernel/debug/tracing
modprobe usbmon
[ -d /sys/kernel/debug/usb/usbmon ] || mount -t debugfs none /sys/kernel/debug
D=$(printf '%03d' "$(cat /sys/bus/usb/devices/$PORT/devnum)")
B=$(cat /sys/bus/usb/devices/$PORT/busnum)
echo 0 > $T/tracing_on
echo nop > $T/current_tracer
echo > $T/trace
echo mono > $T/trace_clock
echo 8192 > $T/buffer_size_kb
echo dwc2_handle_hcd_intr dwc2_hc_nak_intr dwc2_wait_timer_fn > $T/set_ftrace_filter
echo function > $T/current_tracer
echo 1 > $T/events/sched/sched_switch/enable
xr() { sed -n 's/.*"xruns":\([0-9]*\).*/\1/p' /run/aloop/status.json; }
irqs() { awk '$1=="51:"{print $2+$3+$4+$5}' /proc/interrupts; }
alsa() { cat /proc/asound/AIR/pcm0p/sub0/status /proc/asound/A4/pcm0p/sub0/status 2>/dev/null | tr -s ' \n' ' '; echo; }
timeout "$SECONDS_TOTAL" cat /sys/kernel/debug/usb/usbmon/${B}u | awk -v d="$D" -v bus="$B" '
$3 == "C" && index($4, "Zo:" bus ":" d ":") == 1 {
  split($5, a, ":"); urbs++; packets += $6; errors += a[4]
  if (seen) { gap = a[3] - last_frame - $6; while (gap > 8192) gap -= 16384; while (gap < -8192) gap += 16384; if (gap != 0) { print "gap", $2, gap, $6; if (gap > 0) skipped += gap } }
  last_frame = a[3]; seen = 1
}
END { print "urbs", urbs, "packets", packets, "errors", errors, "skipped", skipped + 0 }' > $OUT.gaps &
x=$(xr); i=$(irqs)
echo "start uptime=$(cut -d' ' -f1 /proc/uptime) alsa=$(alsa)"
echo 1 > $T/tracing_on
sleep "$SECONDS_TOTAL"
echo 0 > $T/tracing_on
wait
echo "end uptime=$(cut -d' ' -f1 /proc/uptime) alsa=$(alsa)"
echo "xruns=$(($(xr) - x)) irq51=$(($(irqs) - i))"
for c in 0 2; do echo "cpu$c $(grep -E 'entries|overrun' $T/per_cpu/cpu$c/stats | tr '\n' ' ')"; done
gzip -1 -c $T/trace > $OUT.trace.gz
echo 0 > $T/events/sched/sched_switch/enable
echo nop > $T/current_tracer
echo > $T/set_ftrace_filter
echo > $T/trace
echo 1408 > $T/buffer_size_kb
cat $OUT.gaps | tail -1
ls -l $OUT.trace.gz $OUT.gaps
