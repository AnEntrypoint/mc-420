#!/bin/sh
set -u
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
REPO="$(CDPATH= cd -- "$HERE/../.." && pwd)"
FAILED=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILED=1; }

apk add --no-cache openrc >/dev/null
sed -i 's/^#*rc_sys=.*/rc_sys="docker"/' /etc/rc.conf
mkdir -p /run/openrc /opt/aloop /run/aloop /var/log
touch /run/openrc/softlevel
openrc default >/dev/null 2>&1 || true

cat > /opt/aloop/aloop <<'FAKE'
#!/bin/sh
mkdir -p /run/aloop
while :; do
  printf '{"link":{"peers":0},"sample_clock":{"audio_samples":%s}}' "$(date +%s)" > /run/aloop/status.json
  sleep 0.2
done
FAKE
chmod +x /opt/aloop/aloop
sed -e 's/^depend().*/depend() { :; }/' "$REPO/tools/netboot/etc/init.d/aloop" > /etc/init.d/aloop
chmod +x /etc/init.d/aloop

newest_fake() { pgrep -n -f '^/bin/sh /opt/aloop/aloop'; }

wait_for_new_pid() {
  _old="$1"; _limit="$2"; _t=0
  while [ "$_t" -lt "$_limit" ]; do
    _now=$(newest_fake)
    if [ -n "$_now" ] && [ "$_now" != "$_old" ]; then echo "$_now"; return 0; fi
    sleep 0.1
    _t=$((_t + 1))
  done
  return 1
}

if ! rc-service aloop start > /tmp/start.log 2>&1; then
  fail "rc-service aloop start"
  cat /tmp/start.log
  cat /var/log/aloop.log 2>/dev/null
fi
sleep 1
first=$(newest_fake)
[ -n "$first" ] && pass "aloop runs under supervise-daemon (pid $first)" || fail "aloop did not start"
pgrep -f 'supervise-daemon aloop' >/dev/null && pass "a supervise-daemon process owns aloop" || fail "no supervise-daemon for aloop"
tr '\0' '\n' < "/proc/$first/environ" | grep -qx 'ALOOP_SHARED_POOL=/dev/shm/aloop-pool' \
  && pass "aloop gets ALOOP_SHARED_POOL=/dev/shm/aloop-pool" || fail "aloop's environment has no ALOOP_SHARED_POOL"

uptime_ms() { awk '{ printf "%d", $1 * 1000 }' /proc/uptime; }
supervised_child() { cat /run/openrc/options/aloop/child_pid 2>/dev/null; }

killed_at=$(uptime_ms)
kill -9 "$first"
if second=$(wait_for_new_pid "$first" 50); then
  respawn_ms=$(( $(uptime_ms) - killed_at ))
  if [ "$respawn_ms" -le 1000 ]; then
    pass "kill -9: a new aloop (pid $second) after $respawn_ms ms"
  else
    fail "kill -9: the new aloop (pid $second) came after $respawn_ms ms, over 1 s"
  fi
else
  fail "kill -9: no new aloop within 5 s; supervise-daemon's child_pid is $(supervised_child)"
  ps -o pid,ppid,stat,args
  second=$(newest_fake)
fi

sleep 12
[ "$(supervised_child)" = "$second" ] || fail "supervise-daemon's child_pid $(supervised_child) is not the running aloop $second"
kill -STOP "$second"
stopped_at=$(uptime_ms)
if third=$(wait_for_new_pid "$second" 100); then
  replaced_ms=$(( $(uptime_ms) - stopped_at ))
  if [ "$replaced_ms" -le 5000 ]; then
    pass "SIGSTOP: the health check replaced the stopped aloop after $replaced_ms ms (pid $third)"
  else
    fail "SIGSTOP: the stopped aloop was replaced after $replaced_ms ms, over 5 s"
  fi
else
  fail "SIGSTOP: the stopped aloop was not replaced within 10 s, so the hardware watchdog would reset the board first"
fi
grep -q "^\[health\] aloop $second is killed to be started again: it is stopped" /var/log/aloop.log \
  && pass "the log says why the health check killed aloop" || fail "the health check killed aloop without saying why"

: > /dev/shm/aloop-pool
rc-service aloop stop > /tmp/stop.log 2>&1 || { fail "rc-service aloop stop"; cat /tmp/stop.log; }
sleep 1
[ -z "$(newest_fake)" ] && pass "rc-service aloop stop ends aloop" || fail "aloop survived rc-service aloop stop"
[ ! -e /dev/shm/aloop-pool ] && pass "a deliberate stop clears the shared pool, a respawn keeps it" || fail "the shared pool survived a deliberate stop"
exit $FAILED
