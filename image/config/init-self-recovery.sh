self_recover() {
	if [ -n "$KOPT_debug_init" ]; then
		/bin/busybox sh
		return
	fi
	echo "aloop: ${last_emsg:-boot} failed, rebooting in 5 s" > "$ROOT"/dev/kmsg
	echo "aloop: ${last_emsg:-boot} failed, rebooting in 5 s"
	sync
	sleep 5
	reboot -f
	sleep 60
	echo b > /proc/sysrq-trigger
}
watchdog_starve_after() {
	[ -n "$watchdog_feeder" ] || return 0
	[ -z "$watchdog_deadline" ] || kill -9 $watchdog_deadline 2>/dev/null
	(sleep "$1"; kill -9 $watchdog_feeder) &
	watchdog_deadline=$!
}
watchdog_begin() {
	[ -c /dev/watchdog ] || return 0
	watchdog -F -T 15 -t 5 /dev/watchdog &
	watchdog_feeder=$!
	watchdog_starve_after 60
}
watchdog_progress() {
	watchdog_starve_after 60
}
watchdog_progress_slow() {
	watchdog_starve_after 120
}
watchdog_hand_over() {
	watchdog_starve_after 45
}
