DELAY=$1; CONFIG=$2; FLOOD=$3; TUNE=${4:-none}
sleep $DELAY
up() { cut -d' ' -f1 /proc/uptime; }
status() { cat /run/aloop/status.json; }
apc() { sed -n 's/^ *\([TR]x\) bytes *: *\([0-9]*\)/\1=\2/p' /proc/asound/A25/midi0 | tr '\n' ' '; }
urb() { dmesg | awk '/retire_capture_urb/{n+=$3+1} END{print n+0}'; }
row() { echo "t=$(up) $1 urb=$(urb) $(apc)xruns=$(status | sed -n 's/.*"xruns":\([0-9]*\).*/\1/p') midi=$(status | sed -n 's/.*"midi":{\([^}]*\)}.*/\1/p') synth=$(status | sed -n 's/.*"synth":{\([^}]*\)}.*/\1/p')"; }
cp /tmp/aloop.conf.keep /etc/aloop.conf
case $CONFIG in
  inline) echo 'synth_core = -1' >> /etc/aloop.conf ;;
  restart) echo 'duplex_restart = 1' >> /etc/aloop.conf ;;
  inline-restart) printf 'synth_core = -1\nduplex_restart = 1\n' >> /etc/aloop.conf ;;
esac
[ -n "${TAP_SECONDS:-}" ] && echo "debug_tap_seconds = $TAP_SECONDS" >> /etc/aloop.conf
rc-service aloop restart >/dev/null 2>&1
sleep 20
ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
F=/tmp/mf; rm -f $F; mkfifo $F
(exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!
exec 3>$F
engaged() { status | grep -q '"engaged":true'; }
for i in 1 2 3; do engaged && break; printf '\x90\x62\x7f' >&3; sleep 0.4; printf '\x90\x45\x7f' >&3; sleep 0.1; printf '\x80\x45\x00' >&3; sleep 0.2; printf '\x80\x62\x00' >&3; sleep 2; done
exec 3>&-; kill $NC 2>/dev/null; wait 2>/dev/null
sleep 2
case $TUNE in
  prio40) /tmp/retune $(pidof aloop) 90 40 -1 ;;
  core2) /tmp/retune $(pidof aloop) 90 90 2 ;;
  both40) /tmp/retune $(pidof aloop) 90 40 -1; /tmp/retune $(pidof aloop) 94 41 -1 ;;
  threads) /tmp/retune $(pidof aloop); for p in $(pgrep irq/); do echo "irq pid=$p $(cat /proc/$p/comm) prio=$(awk '{print $40}' /proc/$p/stat) cpu=$(awk '{print $39}' /proc/$p/stat)"; done; cat /proc/interrupts | head -40 ;;
esac
row "$CONFIG flood=$FLOOD tune=$TUNE begin"
[ -n "${GAPS:-}" ] && { sh "/tmp/$GAPS.sh" 42 > /tmp/midi-gaps.txt 2>/dev/null & GP=$!; }
${PIN:-env} /tmp/midi-player $FLOOD 2
[ -n "${GAPS:-}" ] && { wait $GP; echo "usbmon $(tail -1 /tmp/midi-gaps.txt)"; }
row "$CONFIG flood=$FLOOD tune=$TUNE end"
if [ -n "${TAP_SECONDS:-}" ]; then
  kill -USR2 $(pidof aloop); sleep 4
  mv /tmp/aloop-tap.s32 /tmp/tap-m.s32; mv /tmp/aloop-tap.marks /tmp/tap-m.marks
fi
grep 'measured round trip' /var/log/messages | tail -1
status | sed -n 's/.*\("alsa_roundtrip_samples":[^,]*,"latency_bias_samples":[^,]*\).*/\1/p'
