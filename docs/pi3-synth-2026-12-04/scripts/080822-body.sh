rs() { exec 3>&-; kill $NC 2>/dev/null; rc-service aloop restart >/dev/null 2>&1; sleep 14; rm -f $F; mkfifo $F; (exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!; exec 3>$F; }
x() { field xruns; }
l() { sed -n 's/.*"late":\([0-9]*\),.*/\1/p' /run/aloop/status.json | head -1; }
pd() { awk '/^delay/{d=$3} /^avail /{a=$3} END{printf "delay=%s avail=%s", d, a}' /proc/asound/card0/pcm0p/sub0/status; }
cp /etc/aloop.conf /tmp/aloop.conf.keep
sleep 45
for mode in inline threaded inline2 threaded2; do
  cp /tmp/aloop.conf.keep /etc/aloop.conf
  case $mode in inline*) echo 'synth_core = -1' >> /etc/aloop.conf;; esac
  rs; rec 02 4; rec 03 4; rec 04 4; engage; sleep 5
  echo "$mode begin xruns=$(x) late=$(l) $(pd) threaded=$(grep -o '"threaded":[a-z]*' /run/aloop/status.json)"
  for c in 1 2 3 4; do
    kon 3c; sleep 15; echo "$mode n1 xruns=$(x) late=$(l) $(pd)"; koff 3c; sleep 1
    kon 30 34 37 3b; sleep 15; echo "$mode n4 xruns=$(x) late=$(l) $(pd)"; koff 30 34 37 3b; sleep 1
  done
done
cp /tmp/aloop.conf.keep /etc/aloop.conf
rs
echo ABC-DONE
