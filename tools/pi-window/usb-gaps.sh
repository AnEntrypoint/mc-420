#!/bin/sh
SECONDS_TOTAL=${1:-30}
PORT=${2:-1-1.3}
modprobe usbmon
[ -d /sys/kernel/debug/usb/usbmon ] || mount -t debugfs none /sys/kernel/debug
D=$(printf '%03d' "$(cat /sys/bus/usb/devices/$PORT/devnum)")
B=$(cat /sys/bus/usb/devices/$PORT/busnum)
timeout "$SECONDS_TOTAL" cat /sys/kernel/debug/usb/usbmon/${B}u | awk -v d="$D" -v bus="$B" '
$3 == "C" && index($4, "Zo:" bus ":" d ":") == 1 {
  split($5, a, ":"); urbs++; packets += $6; errors += a[4]
  if (seen) { gap = a[3] - last_frame - $6; while (gap > 8192) gap -= 16384; while (gap < -8192) gap += 16384; if (gap != 0) { gaps[gap]++; broken++; if (gap > 0) skipped += gap } }
  last_frame = a[3]; seen = 1
}
END {
  printf "urbs %d packets %d error_packets %d frame_gaps %d skipped_frames %d", urbs, packets, errors, broken, skipped
  for (g in gaps) printf " [%s]x%d", g, gaps[g]
  print ""
}'
