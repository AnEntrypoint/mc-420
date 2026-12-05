FLOOD=${1:-0}
TAG=${2:-run}
up() { cut -d' ' -f1 /proc/uptime; }
status() { cat /run/aloop/status.json; }
midi() { status | sed -n 's/.*"midi":{\([^}]*\)}.*/\1/p'; }
xruns() { status | sed -n 's/.*"xruns":\([0-9]*\).*/\1/p'; }
cp /tmp/aloop.conf.keep /etc/aloop.conf
echo 'debug_tap_seconds = 20' >> /etc/aloop.conf
rc-service aloop restart >/dev/null 2>&1
sleep 20
ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
F=/tmp/lsf; rm -f $F; mkfifo $F
(exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!
exec 3>$F
for i in 1 2 3; do status | grep -q '"engaged":true' && break; printf '\x90\x62\x7f' >&3; sleep 0.4; printf '\x90\x45\x7f' >&3; sleep 0.1; printf '\x80\x45\x00' >&3; sleep 0.2; printf '\x80\x62\x00' >&3; sleep 2; done
exec 3>&-; kill $NC 2>/dev/null; wait 2>/dev/null
sleep 2
modprobe usbmon 2>/dev/null
[ -d /sys/kernel/debug/usb/usbmon ] || mount -t debugfs none /sys/kernel/debug
B=$(cat /sys/bus/usb/devices/1-1.3/busnum)
D=$(printf '%03d' "$(cat /sys/bus/usb/devices/1-1.3/devnum)")
M0=$(midi); X0=$(xruns)
T0=$(up)
timeout 50 cat /sys/kernel/debug/usb/usbmon/${B}u | grep -F "Zo:$B:$D:" | awk '{print $1, $2, $3, $5, $6}' | gzip -1 > /tmp/mon-$TAG.gz &
GP=$!
sleep 3
T1=$(up)
/tmp/midi-player $FLOOD 2
T2=$(up)
wait $GP
T3=$(up)
kill -USR2 $(pidof aloop); sleep 4
mv /tmp/aloop-tap.s32 /tmp/tap-$TAG.s32
echo "marks T0=$T0 T1=$T1 T2=$T2 T3=$T3 flood=$FLOOD"
echo "midi_before=$M0 midi_after=$(midi) xruns_before=$X0 xruns_after=$(xruns) bus=$B dev=$D"
echo "== mon"
base64 /tmp/mon-$TAG.gz
echo "== end"
echo "== tap"
gzip -1 -c /tmp/tap-$TAG.s32 | base64
echo "== endtap"
