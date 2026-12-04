v() { printf '%s = %s\n' "$1" "$2"; }
v uptime "$(cut -d' ' -f1 /proc/uptime)"
v kernel "$(uname -r) $(uname -v)"
v realtime "$(cat /sys/kernel/realtime 2>/dev/null || echo absent)"
v cmdline "$(cat /proc/cmdline)"
v isolated "$(cat /sys/devices/system/cpu/isolated)"
v nohz_full "$(cat /sys/devices/system/cpu/nohz_full 2>/dev/null || echo absent)"
v present "$(cat /sys/devices/system/cpu/present)"
v nproc "$(nproc)"
v getconf_conf "$(getconf _NPROCESSORS_CONF)"
v rt_runtime "$(cat /proc/sys/kernel/sched_rt_runtime_us)/$(cat /proc/sys/kernel/sched_rt_period_us)"
for c in 0 1 2 3; do d=/sys/devices/system/cpu/cpu$c/cpufreq; v "cpu$c governor" "$(cat $d/scaling_governor) cur=$(cat $d/scaling_cur_freq) max=$(cat $d/cpuinfo_max_freq) idle_states=$(ls /sys/devices/system/cpu/cpu$c/cpuidle 2>/dev/null | wc -l)"; done
v lowlatency "$(cat /sys/module/snd_usb_audio/parameters/lowlatency 2>/dev/null || echo unreadable)"
v modprobe_conf "$(cat /etc/modprobe.d/aloop-usb-audio.conf)"
v snd_params "$(ls /sys/module/snd_usb_audio/parameters | tr '\n' ' ')"
v throttled "$(/tmp/throttled 2>/dev/null || vcgencmd get_throttled 2>/dev/null || echo 'absent: copy the static build of tools/pi-window/throttled.c to /tmp')"
v temp "$(cat /sys/class/thermal/thermal_zone0/temp)"
v hwmon "$(for h in /sys/class/hwmon/hwmon*; do echo -n "$(cat $h/name) $(cat $h/in0_lcrit_alarm 2>/dev/null); "; done)"
echo '== irq affinity'
for d in /proc/irq/[0-9]*; do n=${d##*/}; name=$(ls -d $d/*/ 2>/dev/null | sed "s|$d/||;s|/$||" | tr '\n' ' '); [ -n "$name" ] && echo "irq $n affinity=$(cat $d/smp_affinity) effective=$(cat $d/effective_affinity 2>/dev/null) $name"; done
v default_affinity "$(cat /proc/irq/default_smp_affinity)"
echo '== interrupts delta over 5 s'
cat /proc/interrupts > /tmp/i.a; sleep 5; cat /proc/interrupts > /tmp/i.b
awk 'NR==FNR{if(FNR>1){a[$1]=$2" "$3" "$4" "$5}next} FNR>1{split(a[$1],p," "); d0=$2-p[1]; d1=$3-p[2]; d2=$4-p[3]; d3=$5-p[4]; if(d0+d1+d2+d3>0){tail=""; for(i=6;i<=NF;i++)tail=tail" "$i; print $1, "cpu0="d0, "cpu1="d1, "cpu2="d2, "cpu3="d3, tail}}' /tmp/i.a /tmp/i.b
echo '== softirqs delta 5 s'
cat /proc/softirqs > /tmp/s.a; sleep 5; cat /proc/softirqs > /tmp/s.b
awk 'NR==FNR{if(FNR>1){a[$1]=$2" "$3" "$4" "$5}next} FNR>1{split(a[$1],p," "); print $1, "cpu0="$2-p[1], "cpu1="$3-p[2], "cpu2="$4-p[3], "cpu3="$5-p[4]}' /tmp/s.a /tmp/s.b
echo '== threads able to run or last run on core 3 (and aloop threads)'
A=$(pidof aloop)
for t in /proc/[0-9]*/task/[0-9]*; do st=$(cat $t/stat 2>/dev/null) || continue; rest=${st##*) }; set -- $rest; cpu=${37}; prio=${38}; pol=${39}; al=$(awk '/Cpus_allowed_list/{print $2}' $t/status); pid=${t#/proc/}; pid=${pid%%/*}; comm=$(cat $t/comm); if [ "$pid" = "$A" ]; then echo "aloop tid=${t##*/} comm=$comm last_cpu=$cpu allowed=$al rt=$prio policy=$pol ticks=$(( ${12} + ${13} ))"; elif [ "$al" = 3 ] || [ "$cpu" = 3 ]; then echo "other pid=$pid tid=${t##*/} comm=$comm last_cpu=$cpu allowed=$al rt=$prio policy=$pol ticks=$(( ${12} + ${13} ))"; fi; done
echo '== log'; grep -hE '\[aloop\]|\[synth\]|\[rt-tune\]|\[boot\]' /var/log/messages /var/log/aloop.log 2>/dev/null | tail -30
