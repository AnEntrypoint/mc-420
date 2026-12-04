for MODE in "$@"; do
  cp /tmp/aloop.conf.keep /etc/aloop.conf
  echo "display = $MODE" >> /etc/aloop.conf
  rc-service aloop restart >/dev/null 2>&1
  sleep 20
  ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
  held=$(ls -l /proc/$(pidof aloop)/fd 2>/dev/null | grep -c ttyACM)
  for window in 1 2; do
    echo "display=$MODE ttyACM_open=$held window=$window $(sh /tmp/usb-gaps.sh 30 | sed 's/ \[.*//')"
  done
done
cp /tmp/aloop.conf.keep /etc/aloop.conf
rc-service aloop restart >/dev/null 2>&1
echo done
