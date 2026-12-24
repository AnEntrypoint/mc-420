MODE=$1; DUR=${2:-1800}
F=/tmp/mf; rm -f $F; mkfifo $F
(exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!
exec 3>$F
s() { printf "$1" >&3; }
on0() { s "\\x90\\x$1\\x7f"; }; off0() { s "\\x80\\x$1\\x00"; }
tap() { on0 $1; sleep 0.1; off0 $1; }
kon() { for n in "$@"; do s "\\x91\\x$n\\x64"; done; }
koff() { for n in "$@"; do s "\\x81\\x$n\\x00"; done; }
cc() { s "\\xb0\\x$1\\x$2"; }
field() { sed -n "s/.*\"$1\":\([^,}]*\).*/\1/p" /run/aloop/status.json; }
row() { P=$(pidof aloop); st=$(cat /run/aloop/status.json); echo "t=$(cut -d' ' -f1 /proc/uptime) $1 xruns=$(field xruns) busy=$(echo "$st" | sed -n 's/.*"core_busy":\[\([^]]*\)\].*/\1/p') synth=$(echo "$st" | sed -n 's/.*"synth":{\([^}]*\)}.*/\1/p') play=$(echo "$st" | sed -n 's/.*"play":\([0-9]*\).*/\1/p') gaps=$(grep -c 'diag-gap' /var/log/messages) irq=$(awk '$1=="51:"{print $2+$3+$4+$5}' /proc/interrupts) temp=$(cat /sys/class/thermal/thermal_zone0/temp)"; }
engage() { for i in 1 2 3; do [ "$(echo $(cat /run/aloop/status.json) | grep -c '"engaged":true')" -ge 1 ] && return; on0 62; sleep 0.4; tap 45; sleep 0.2; off0 62; sleep 2; done; }
rec() { on0 $1; sleep 0.1; off0 $1; kon 3c 40 43; sleep ${2:-4}; koff 3c 40 43; on0 $1; sleep 0.1; off0 $1; sleep 6; }
row start
engage; sleep 2; row engaged
kon 3c; sleep 3; row note1; koff 3c; sleep 1
rec 02 4; row loop0
rec 03 4; row loop1
rec 04 4; row loop2
if [ $MODE = smoke ]; then
  kon 30 34 37 3b; sleep 8; row chord4; koff 30 34 37 3b; sleep 1
  kon 30 34 37 3b 3e 41 45 48; sleep 8; row chord8; koff 30 34 37 3b 3e 41 45 48; sleep 2; row released
  echo; cat /run/aloop/status.json | head -c 600; echo
else
  END=$(( $(cut -d. -f1 /proc/uptime) + DUR )); n=0
  while [ $(cut -d. -f1 /proc/uptime) -lt $END ]; do
    n=$((n+1))
    kon 3c; sleep 28; row c1; koff 3c; sleep 2
    kon 30 34 37 3b; sleep 28; row c4; koff 30 34 37 3b; sleep 2
    kon 30 34 37 3b 3e 41 45 48; sleep 18; row c8; koff 30 34 37 3b 3e 41 45 48; sleep 2
    kon 3c 43; for k in 30 31 32 33 34 35 36 37; do for v in 10 40 70 30; do cc $k $v; sleep 0.25; done; done; row dials
    on0 62; sleep 0.3; for k in 30 31 32 33 34 35 36 37; do for v in 10 40 70 30; do cc $k $v; sleep 0.25; done; done; off0 62; row sdials; koff 3c 43
    engage; sleep 1
  done
  row end
fi
exec 3>&-; kill $NC 2>/dev/null
