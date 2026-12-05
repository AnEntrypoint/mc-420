SECONDS_TOTAL=${1:-30}
PORT=${2:-1-1.3}
OUT=${3:-/tmp/mon.air}
modprobe usbmon
[ -d /sys/kernel/debug/usb/usbmon ] || mount -t debugfs none /sys/kernel/debug
D=$(printf '%03d' "$(cat /sys/bus/usb/devices/$PORT/devnum)")
B=$(cat /sys/bus/usb/devices/$PORT/busnum)
timeout "$SECONDS_TOTAL" cat /sys/kernel/debug/usb/usbmon/${B}u > "$OUT.all"
grep -F "Zo:$B:$D:" "$OUT.all" | awk '{ print $1, $2, $3, $5, $6 }' | gzip -1 > "$OUT.gz"
rm -f "$OUT.all"
echo "lines $(zcat "$OUT.gz" | wc -l) bytes $(wc -c < "$OUT.gz")"
