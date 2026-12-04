SECONDS_TOTAL=${1:-30}
shift
xr() { sed -n 's/.*"xruns":\([0-9]*\).*/\1/p' /run/aloop/status.json; }
unbound() { echo "$1" > /sys/bus/usb/drivers/usb/unbind; }
rebind() { echo "$1" > /sys/bus/usb/drivers/usb/bind; }
for CASE in "$@"; do
  PORTS=$(echo "$CASE" | tr '+' ' ')
  [ "$CASE" = none ] && PORTS=
  for p in $PORTS; do unbound $p; done
  sleep 5
  x=$(xr)
  line=$(sh /tmp/usb-gaps.sh $SECONDS_TOTAL)
  y=$(xr)
  echo "unbound=$CASE seconds=$SECONDS_TOTAL xruns=$((y - x)) $line"
  for p in $PORTS; do rebind $p; done
  sleep 3
done
echo done
