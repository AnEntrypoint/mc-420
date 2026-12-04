DELAY=$1; CONFIG=$2
sleep $DELAY
up() { cut -d' ' -f1 /proc/uptime; }
status() { cat /run/aloop/status.json; }
stat() { awk '/^cpu/{t=0; for(i=2;i<=NF;i++)t+=$i; print $1, t, $5+$6}' /proc/stat; }
pct() { echo "$1" > /tmp/stat.a; stat > /tmp/stat.b; awk 'NR==FNR{t[$1]=$2;i[$1]=$3;next} {d=$2-t[$1]; if(d>0) printf "%s=%.0f ", $1, 100*(d-($3-i[$1]))/d}' /tmp/stat.a /tmp/stat.b; }
cp /tmp/aloop.conf.keep /etc/aloop.conf
case $CONFIG in
  inline) echo 'synth_core = -1' >> /etc/aloop.conf ;;
esac
rc-service aloop restart >/dev/null 2>&1
sleep 20
ifconfig lo 127.0.0.1 netmask 255.0.0.0 up
F=/tmp/mf; rm -f $F; mkfifo $F
(exec nc 127.0.0.1 9401 < $F >/dev/null) & NC=$!
exec 3>$F
s() { printf "$1" >&3; }
on0() { s "\\x90\\x$1\\x7f"; }; off0() { s "\\x80\\x$1\\x00"; }
kon() { for note in "$@"; do s "\\x91\\x$note\\x64"; done; }
koff() { for note in "$@"; do s "\\x81\\x$note\\x00"; done; }
engaged() { status | grep -q '"engaged":true'; }
for i in 1 2 3; do engaged && break; on0 62; sleep 0.4; on0 45; sleep 0.1; off0 45; sleep 0.2; off0 62; sleep 2; done
rec() { on0 $1; sleep 0.1; off0 $1; kon 3c; sleep 3; koff 3c; on0 $1; sleep 0.1; off0 $1; sleep 5; }
rec 02
echo "MARK $(up)"
step() { name=$1; a=$(stat); x=$(status | sed -n 's/.*"xruns":\([0-9]*\).*/\1/p'); sleep 13; y=$(status | sed -n 's/.*"xruns":\([0-9]*\).*/\1/p'); echo "$CONFIG $name xruns=$((y-x)) cpu: $(pct "$a") busy=$(status | sed -n 's/.*"core_busy":\[\([^]]*\)\].*/\1/p') play=$(status | sed -n 's/.*"play":\([0-9]*\).*/\1/p') late=$(status | sed -n 's/.*"late":\([0-9]*\).*/\1/p')"; }
step loops
kon 3c; step loops+1; koff 3c
kon 30 34 37 3b; step loops+4; koff 30 34 37 3b
exec 3>&-; kill $NC 2>/dev/null
