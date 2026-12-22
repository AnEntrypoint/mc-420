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
watchdog_begin() {
	[ -c /dev/watchdog ] || return 0
	watchdog -F -T 60 -t 5 /dev/watchdog &
	watchdog_feeder=$!
	(sleep 180; kill -9 $watchdog_feeder) &
	watchdog_deadline=$!
}
watchdog_hand_over() {
	[ -n "$watchdog_feeder" ] || return 0
	kill -9 $watchdog_deadline $watchdog_feeder
}

