snap() {
  for t in /proc/[0-9]*/task/[0-9]*; do
    ns=$(cut -d' ' -f1 $t/schedstat 2>/dev/null) || continue
    echo "${t##*/} $(tr ' ' '_' < $t/comm 2>/dev/null) $ns"
  done
}
for FLOOD in "$@"; do
  /tmp/midi-player $FLOOD 1 > /tmp/mc.out 2>&1 &
  MP=$!
  sleep 4
  snap > /tmp/mc.a
  sleep 10
  snap > /tmp/mc.b
  wait $MP
  echo "== flood=$FLOOD $(cat /tmp/mc.out) cpu milliseconds per thread over about 10 s, above 20"
  awk 'NR==FNR{a[$1]=$3;next} ($1 in a) {ms=($3-a[$1])/1e6; if (ms>=20) printf "%.0f %s tid=%s\n", ms, $2, $1; total+=ms} END{printf "%.0f all_threads\n", total}' /tmp/mc.a /tmp/mc.b | sort -k1 -n -r
done
for t in /proc/$(pidof aloop)/task/*; do st=$(cat $t/stat); set -- ${st##*) }; echo "aloop tid=${t##*/} comm=$(cat $t/comm) cpu=${37} rt=${38}"; done
