DELAY=$1; CYCLES=$2; shift 2
sleep $DELAY
up() { cut -d' ' -f1 /proc/uptime; }
field() { sed -n "s/.*\"$1\":\([^,}]*\).*/\1/p" /run/aloop/status.json; }
synth() { sed -n 's/.*"synth":{\([^}]*\)}.*/\1/p' /run/aloop/status.json; }
row() { echo "t=$(up) $1 xruns=$(field xruns) busy=$(sed -n 's/.*"core_busy":\[\([^]]*\)\].*/\1/p' /run/aloop/status.json) synth=$(synth) $(/tmp/throttled 2>/dev/null)"; }
s() { printf "$1" >&3; }
on0() { s "\\x90\\x$1\\x7f"; }; off0() { s "\\x80\\x$1\\x00"; }
kon() { for note in "$@"; do s "\\x91\\x$note\\x$VEL"; done; }
koff() { for note in "$@"; do s "\\x81\\x$note\\x00"; done; }
engage() { for i in 1 2 3; do synth | grep -q '"engaged":true' && return; on0 62; sleep 0.4; on0 45; sleep 0.1; off0 45; sleep 0.2; off0 62; sleep 2; done; }
echo "launch t=$(up) md5=$(md5sum /opt/aloop/aloop | cut -c1-32)"
for CFG in "$@"; do
  cp /tmp/aloop.conf.keep /etc/aloop.conf
  VEL=64
  CHORD="30 34 37 3b"
  LOOP=
  case $CFG in
    loopcore3) LOOP=1 ;;
    loopinline) LOOP=1; echo 'synth_core = -1' >> /etc/aloop.conf ;;
    core3two) CHORD="30 37" ;;
    core3three) CHORD="30 34 37" ;;
    inline) echo 'synth_core = -1' >> /etc/aloop.conf ;;
    restart) echo 'duplex_restart = 1' >> /etc/aloop.conf ;;
    refill) echo 'playback_refill = 1' >> /etc/aloop.conf ;;
    norefill) echo 'playback_refill = 0' >> /etc/aloop.conf ;;
  esac
  [ -n "${TAP_SECONDS:-}" ] && echo "debug_tap_seconds = $TAP_SECONDS" >> /etc/aloop.conf
  rc-service aloop restart >/dev/null 2>&1
  sleep 20
  ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
  F=/tmp/mf; rm -f $F; mkfifo $F
  (exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!
  exec 3>$F
  engage; sleep 5
  if [ -n "$LOOP" ]; then
    kon 3c; sleep 1; on0 02; sleep 0.1; off0 02; sleep 3; on0 02; sleep 0.1; off0 02; sleep 0.5; koff 3c; sleep 1
  fi
  row "$CFG begin"
  echo "$CFG before notes $(sed -n 's/.*\("alsa_roundtrip_samples":[^,]*\).*/\1/p' /run/aloop/status.json)"
  cycle=0
  while [ $cycle -lt $CYCLES ]; do
    cycle=$((cycle+1))
    if [ -n "$LOOP" ]; then sleep 20; row "$CFG loop play=$(field play)"; continue; fi
    kon 3c; sleep 8; row "$CFG n1"; koff 3c; sleep 2
    kon $CHORD; sleep 8; row "$CFG n4"; koff $CHORD; sleep 2
  done
  row "$CFG end"
  echo "$CFG $(sed -n 's/.*\("alsa_roundtrip_samples":[^,]*,"latency_bias_samples":[^,]*\).*/\1/p' /run/aloop/status.json)"
  if [ -n "${TAP_SECONDS:-}" ]; then
    kill -USR2 $(pidof aloop); sleep 4
    mv /tmp/aloop-tap.s32 /tmp/tap-$CFG.s32; mv /tmp/aloop-tap.marks /tmp/tap-$CFG.marks
    echo "tap $CFG $(wc -c < /tmp/tap-$CFG.s32)"
  fi
  grep 'measured round trip' /var/log/messages | tail -1
  sleep 5
  exec 3>&-; kill $NC 2>/dev/null
done
cp /tmp/aloop.conf.keep /etc/aloop.conf
rc-service aloop restart >/dev/null 2>&1
sleep 15
ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
echo "done t=$(up)"
