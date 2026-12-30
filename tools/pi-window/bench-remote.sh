#!/bin/sh
LOG=${ALOOP_LOG:-/var/log/aloop.log}
AUDIO_MARK='[boot] first audio block'

now() { cut -d' ' -f1 /proc/uptime; }
aloop_pid() { pidof aloop | cut -d' ' -f1; }
audio_marks() { grep -cF "$AUDIO_MARK" "$LOG"; }

identity() {
  echo "sha=$(sha256sum /opt/aloop/aloop | cut -c1-64)"
  echo "record=$(tr '\n' ' ' < /opt/aloop/aloop.build)"
  echo "kernel=$(uname -r)"
  echo "version=$(uname -v)"
  echo "root=$([ -s /etc/aloop-boot-root ] && tr '\n' ' ' < /etc/aloop-boot-root || echo package-install)"
  echo "uptime=$(now)"
  echo "pid=$(aloop_pid)"
  echo "firstAudio=$(grep -F "$AUDIO_MARK" "$LOG" | tail -n 1 | grep -oE '[0-9.]+ s$' | cut -d' ' -f1)"
  echo "firmwareFailures=$(dmesg | grep -icE 'firmware.*failed|failed.*firmware')"
  echo "undervoltage=$(dmesg | grep -ic undervolt)"
  echo "crashed=$(rc-status -a | grep -c crashed)"
}

devices() {
  echo "usbCards=$(cat /proc/asound/card*/usbid | wc -l)"
  echo "midiPorts=$(ls /dev/snd | grep -c '^midi')"
  echo "wifiDriver=$(find -L /lib/modules -name 'brcmfmac.ko*' | wc -l)"
  echo "bluetooth=$(ls /sys/class/bluetooth | wc -l)"
  echo "dri=$(ls /dev/dri | grep -c '^card')"
  echo "screens=$(cat /sys/class/drm/card*/status | grep -c '^connected')"
  echo "displayLine=$(grep -F '[display]' "$LOG" | tail -n 1)"
}

irq() {
  echo "isolated=$(cat /sys/devices/system/cpu/isolated)"
  for d in /proc/[0-9]*; do
    name=$(cat "$d/comm") || continue
    case "$name" in irq/*xhci*|irq/*dwc2*) ;; *) continue ;; esac
    set -- $(sed 's/.*) //' "$d/stat")
    shift 37
    echo "thread=$name $1 $2 $(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$d/status")"
  done
}

firewall() {
  rules=$(nft list ruleset)
  echo "ssh=$(echo "$rules" | grep -c 'iifname "wlan0" tcp dport 22 drop')"
  echo "reboot=$(echo "$rules" | grep -c 'iifname "wlan0" udp dport 4446 drop')"
  echo "token=$([ -s /run/aloop/remote-token ] && echo present || echo absent)"
}

look_at_threads() {
  for t in /proc/"$pid"/task/*; do
    [ -z "$thread" ] || grep -q "^$thread" "$t/comm" || continue
    set -- $(sed 's/.*) //' "$t/stat")
    shift 11
    echo "$when=${t##*/} $(sed -n 's/^voluntary_ctxt_switches:[[:space:]]*//p' "$t/status") $1 $2 $(cut -d' ' -f1 "$t/schedstat")"
  done
}

wakes() {
  seconds=$1 process=$2 thread=${3:-}
  pid=$(pidof "$process" | cut -d' ' -f1)
  [ -n "$pid" ] || { echo "missing=$process"; return 0; }
  echo "pages=$(cat /proc/net/tcp /proc/net/tcp6 | awk '$2 ~ /:0050$/ && $4 == "01"' | wc -l)"
  when=from; look_at_threads
  sleep "$seconds"
  when=to; look_at_threads
}

signal_aloop() {
  old=$(aloop_pid)
  [ -n "$old" ] || { echo "missing=aloop"; return 0; }
  before=$(audio_marks)
  trap 'kill -CONT "$old"' EXIT
  echo "pidBefore=$old"
  echo "from=$(now)"
  kill "-$1" "$old"
  polls=0 new=
  while [ "$polls" -lt 400 ] && [ -z "$new" ]; do
    new=$(pidof aloop | tr ' ' '\n' | grep -vx "$old" | head -n 1)
    polls=$((polls + 1))
    sleep 0.05
  done
  echo "pidAfter=$new"
  echo "pidAt=$(now)"
  while [ "$polls" -lt 800 ] && [ "$(audio_marks)" -le "$before" ]; do
    polls=$((polls + 1))
    sleep 0.05
  done
  [ "$(audio_marks)" -le "$before" ] || echo "audioAt=$(now)"
}

service_stop() {
  trap 'rc-service aloop start > /dev/null; echo "startedAt=$(now)"' EXIT
  trap 'exit 1' HUP INT TERM
  echo "from=$(now)"
  rc-service aloop stop > /dev/null
  sleep "$1"
  echo "running=$(pidof aloop | wc -w)"
  echo "pool=$(ls /dev/shm/aloop-pool | wc -l)"
  echo "stillUp=$(now)"
}

replug() {
  card=${2#hw:}
  card=${card%%,*}
  number=$card
  for c in /proc/asound/card[0-9]*; do
    [ "$(cat "$c/id")" != "$card" ] || number=${c##*card}
  done
  interface=$(readlink -f "${SYS:-/sys}/class/sound/card$number/device")
  port=${interface%/*}
  [ -w "$port/authorized" ] || { echo "missing=authorized"; return 0; }
  trap 'echo 1 > "$port/authorized"; echo "back=$(cat "$port/authorized")"' EXIT
  trap 'exit 1' HUP INT TERM
  echo 0 > "$port/authorized"
  sleep "$1"
}

sender_lost() {
  sender=$(printf ':%04X' "$1")
  nft add table inet aloop_bench
  trap 'nft delete table inet aloop_bench; echo "answersAgain=$(now)"' EXIT
  trap 'exit 1' HUP INT TERM
  nft add chain inet aloop_bench input '{ type filter hook input priority -10; policy accept; }'
  nft add rule inet aloop_bench input tcp sport "$1" tcp dport 9401 drop || { echo "missing=nft"; return 0; }
  echo "lostAt=$(now)"
  polls=0
  while [ "$polls" -lt $(($2 * 20)) ]; do
    awk -v s="$sender" '$2 ~ /:24B9$/ && substr($3, length($3) - 4) == s && $4 == "01" { held = 1 } END { exit !held }' "${TCP_TABLE:-/proc/net/tcp}" || { echo "letGoAt=$(now)"; return 0; }
    polls=$((polls + 1))
    sleep 0.05
  done
}

wifi() {
  echo "role=$(cat /run/aloop/wifi_role)"
  echo "type=$(iw dev wlan0 info | sed -n 's/.*type //p')"
  echo "stations=$(iw dev wlan0 station dump | grep -c '^Station')"
  echo "joined=$(grep -cF 'joined the network' "$LOG")"
}

wifi_wake() { rc-service net-idle wake > /dev/null; }

wifi_drop() {
  trap 'ip link set wlan0 up' EXIT
  trap 'exit 1' HUP INT TERM
  ip link set wlan0 down
  sleep "$1"
}

cable() {
  setsid sh -c "sleep $(($1 + ${CABLE_BACKUP:-20})); ip link set eth0 up; sleep ${CABLE_RETRY:-15}; [ \"\$(cat ${SYS_NET:-/sys/class/net}/eth0/carrier)\" = 1 ] || { ip link set eth0 down; ip link set eth0 up; }" > /dev/null 2>&1 < /dev/null &
  trap 'ip link set eth0 up' EXIT
  trap 'exit 1' HUP INT TERM
  sleep 1
  ip link set eth0 down
  sleep "$1"
}

power_cut() {
  sleep 1
  sync
  echo b > "${SYSRQ:-/proc/sysrq-trigger}"
}

lab_door() {
  if [ "$1" = open ]; then touch /run/aloop/lab-keyboard; else rm -f /run/aloop/lab-keyboard; fi
}

hold_restarts() { echo "$(($(cut -d. -f1 /proc/uptime) + $1)) $2" > /run/aloop/restart-held; }

let_restarts() { rm -f /run/aloop/restart-held; }

base_again() { rc-service aloop restart > /dev/null; }

pinned_to() {
  for t in /proc/"$pid"/task/*; do
    grep -qx "Cpus_allowed_list:[[:space:]]*$1" "$t/status" && echo "$t/stat"
  done
}

ticks_of() {
  [ -n "$*" ] || { ticks=-; return; }
  ticks=0
  for stat in "$@"; do
    read -r line < "$stat" || { ticks=-; return; }
    line=${line##*) }
    count_ticks $line
  done
}

count_ticks() { ticks=$((ticks + ${12} + ${13})); }

first_line() { value=-; [ -r "$1" ] && read -r value < "$1"; [ -n "$value" ] || value=-; }

heat() {
  sys=${SYS:-/sys}
  pid=$(aloop_pid)
  audio=$(pinned_to 1) synth=$(pinned_to 3)
  flags=
  for f in "$sys"/devices/platform/soc*/*firmware*/get_throttled; do [ -r "$f" ] && flags=$f; done
  left=$1
  while [ "$left" -ge 0 ] && [ -e "${HEAT_OUT:-/tmp/bench-heat.out}" ]; do
    read -r up rest < /proc/uptime
    first_line "$sys/class/thermal/thermal_zone0/temp"; temp=$value
    first_line "$sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"; khz=$value
    first_line "$flags"; throttled=$value
    ticks_of $audio; one=$ticks
    ticks_of $synth
    echo "s=$up $temp $khz $throttled $one $ticks"
    left=$((left - 1))
    sleep 1
  done
}

governor_later() {
  sleep "$1"
  for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo "$2" > "$f"; done
}

helpers_gone() {
  rm -f /tmp/pi-lane/power-sampler /tmp/pi-lane/pmu-blocks
  rmdir /tmp/pi-lane
}

"$@" 2> /dev/null
echo "done=1"