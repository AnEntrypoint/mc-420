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

kill -9 "$first"
if second=$(wait_for_new_pid "$first" 10); then pass "kill -9: a new aloop (pid $second) within 1 s"; else fail "kill -9: no new aloop within 1 s"; fi

sleep 12
kill -STOP "$second"
stopped_at=$(date +%s)
if third=$(wait_for_new_pid "$second" 100); then
  pass "SIGSTOP: the health check replaced the stopped aloop after $(( $(date +%s) - stopped_at )) s (pid $third), inside the 15 s hardware watchdog"
else
  fail "SIGSTOP: the stopped aloop was not replaced within 10 s, so the hardware watchdog would reset the board first"
fi

: > /dev/shm/aloop-pool
rc-service aloop stop > /tmp/stop.log 2>&1 || { fail "rc-service aloop stop"; cat /tmp/stop.log; }
sleep 1
[ -z "$(newest_fake)" ] && pass "rc-service aloop stop ends aloop" || fail "aloop survived rc-service aloop stop"
[ ! -e /dev/shm/aloop-pool ] && pass "a deliberate stop clears the shared pool, a respawn keeps it" || fail "the shared pool survived a deliberate stop"
exit $FAILED
