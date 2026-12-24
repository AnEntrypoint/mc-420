#!/bin/bash
set -uo pipefail
export LC_ALL=C MTOOLS_SKIP_CHECK=1

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <aloop-pi3.img|aloop-pi3.img.gz> <log dir>" >&2
  exit 2
fi

image_in=$1
mkdir -p "$2" || exit 2
log_dir=$(cd "$2" && pwd)
work_dir=${QEMU_BOOT_WORK_DIR:-$log_dir.work}
boot_timeout_s=${BOOT_TIMEOUT:-600}
settle_after_aloop_s=${SETTLE_AFTER_ALOOP:-30}
require_prebuilt_root=${REQUIRE_PREBUILT_ROOT:-0}
dtb_name=${DTB_NAME:-bcm2710-rpi-3-b.dtb}
console_args=${QEMU_CONSOLE_ARGS:-earlycon=pl011,mmio32,0x3f201000 console=ttyS0,115200}
unemulated_hardware_args=${QEMU_UNEMULATED_HARDWARE_ARGS-initcall_blacklist=bcm2835_wdt_driver_init}
verbosity_args=${WITNESS_VERBOSITY_ARGS:-noquiet loglevel=7 printk.time=1}
firmware_bootargs_fallback="coherent_pool=1M 8250.nr_uarts=1"

pl011_raw=$log_dir/uart0-pl011.raw
mini_uart_raw=$log_dir/uart1-mini.raw
pl011_log=$log_dir/uart0-pl011.log
mini_uart_log=$log_dir/uart1-mini.log
merged_log=$log_dir/boot.log
timeline_file=$log_dir/timeline.txt

aloop_regex='\* Starting aloop'
apk_install_regex='\([0-9]+/[0-9]+\) Installing'
emergency_regex='initramfs emergency recovery shell launched|Launching emergency recovery shell'
panic_regex='Kernel panic - not syncing'
reboot_regex='failed, rebooting in|reboot: Restarting system|reboot: Power down'

qemu_pid=
qemu_exit=
stamp_pids=()

die() {
  echo "qemu-boot: $*" >&2
  exit 1
}

stop_qemu() {
  [ -n "$qemu_pid" ] || return 0
  if kill -0 "$qemu_pid" 2>/dev/null; then
    kill -TERM "$qemu_pid" 2>/dev/null
    for _ in 1 2 3 4 5 6 7 8 9 10; do
      kill -0 "$qemu_pid" 2>/dev/null || break
      sleep 1
    done
    kill -KILL "$qemu_pid" 2>/dev/null
  fi
  wait "$qemu_pid" 2>/dev/null
  qemu_exit=$?
  qemu_pid=
}

stop_stampers() {
  local pid running
  for _ in 1 2 3 4 5 6 7 8 9 10; do
    running=0
    for pid in "${stamp_pids[@]}"; do kill -0 "$pid" 2>/dev/null && running=1; done
    [ "$running" = 1 ] || break
    sleep 1
  done
  for pid in "${stamp_pids[@]}"; do
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
  done
  stamp_pids=()
}

cleanup() {
  stop_qemu
  [ "${#stamp_pids[@]}" -eq 0 ] || stop_stampers
  rm -rf "$work_dir"
}
trap cleanup EXIT

stamp_lines() {
  local t0_us=$1 line now_us elapsed_us
  while IFS= read -r line || [ -n "$line" ]; do
    now_us=${EPOCHREALTIME/./}
    elapsed_us=$((now_us - t0_us))
    printf '%d.%03d %s\n' $((elapsed_us / 1000000)) $((elapsed_us % 1000000 / 1000)) "$line"
  done
}

follow_uart() {
  tail -n +1 -F --pid="$qemu_pid" "$1" 2>/dev/null | stamp_lines "$t0_us" 2>/dev/null
}

clean_text() {
  sed -e 's#\x1b\[[0-9;?]*[ -/]*[@-~]##g' -e 's#\x1b[()][0-9A-Za-z]##g' -e 's#\x1b[=>78DEHMc]##g' \
    | tr -d '\000-\010\013-\037\177'
}

uart_text_has() {
  cat "$pl011_log" "$mini_uart_log" 2>/dev/null | clean_text | grep -Eq -- "$1"
}

tag_lines() {
  awk -v tag="$2" '{ stamp = $1; sub(/^[^ ]* ?/, ""); print stamp " " tag " | " $0 }' "$1"
}

fat_get() {
  mcopy -n -i "$fat_image" "::$1" "$2"
}

default_runlevel_regex() {
  local ovl_dir=$work_dir/apkovl svc_path svc declared announced messages=() names=()
  [ -f "$work_dir/aloop.apkovl.tar.gz" ] || return 0
  mkdir -p "$ovl_dir"
  tar -xzf "$work_dir/aloop.apkovl.tar.gz" -C "$ovl_dir" --no-same-owner --no-same-permissions 2>/dev/null
  for svc_path in "$ovl_dir"/etc/runlevels/default/*; do
    [ -e "$svc_path" ] || [ -L "$svc_path" ] || continue
    svc=${svc_path##*/}
    declared=$(sed -n "s/^name=[\"']\{0,1\}\([^\"']*\)[\"']\{0,1\}\$/\1/p" "$ovl_dir/etc/init.d/$svc" 2>/dev/null | head -n 1)
    names+=("${declared:-$svc}")
    messages+=("Starting ${declared:-$svc}")
    announced=$(sed -n 's/^[[:space:]]*ebegin "\([^"$]*\)".*/\1/p' "$ovl_dir/etc/init.d/$svc" 2>/dev/null | grep -v '^Stopping' | head -n 1)
    [ -z "$announced" ] || messages+=("$(printf '%s' "$announced" | sed 's/[][\.*^$+?(){}|]/\\&/g')")
  done
  [ "${#names[@]}" -gt 0 ] || return 0
  printf '%s\n' "${names[@]}" > "$log_dir/default-runlevel-services.txt"
  printf '\\* (%s)( |\\.|$)' "$(IFS='|'; printf '%s' "${messages[*]}")"
}

reached_label="nothing"
mark() {
  local label=$1 regex=$2 hit
  if [ -z "$regex" ]; then
    printf '%9s    %-34s no pattern (no default runlevel in the apkovl)\n' - "$label"
    return
  fi
  hit=$(grep -m1 -E -- "$regex" "$merged_log")
  if [ -n "$hit" ]; then
    printf '%9s s  %-34s %s\n' "${hit%% *}" "$label" "$(printf '%s' "${hit#* }" | cut -c1-150)"
    reached_label=$label
  else
    printf '%9s    %-34s not reached\n' - "$label"
  fi
}

command -v qemu-system-aarch64 >/dev/null || die "qemu-system-aarch64 is missing (apt package qemu-system-arm)"
command -v mcopy >/dev/null || die "mcopy is missing (apt package mtools)"
[ -f "$image_in" ] || die "no image at $image_in"

rm -rf "$work_dir"
mkdir -p "$work_dir" || die "cannot create $work_dir"
sd_image=$work_dir/sd.img
case "$image_in" in
  *.gz) gzip -dc "$image_in" > "$sd_image" || die "cannot decompress $image_in" ;;
  *) cp "$image_in" "$sd_image" || die "cannot copy $image_in" ;;
esac

image_bytes=$(stat -c %s "$sd_image")
sd_bytes=1
while [ "$sd_bytes" -lt "$image_bytes" ]; do sd_bytes=$((sd_bytes * 2)); done
[ "$sd_bytes" -eq "$image_bytes" ] || truncate -s "$sd_bytes" "$sd_image" || die "cannot grow the SD image to $sd_bytes bytes"

fat_start_sector=$(od -An -tu4 -j454 -N4 "$sd_image" | tr -d ' ')
[ "${fat_start_sector:-0}" -gt 0 ] || die "the MBR names no first partition"
fat_image="$sd_image@@$((fat_start_sector * 512))"

fat_get boot/vmlinuz-rpi "$work_dir/vmlinuz-rpi" || die "the FAT has no boot/vmlinuz-rpi"
fat_get boot/initramfs-rpi "$work_dir/initramfs-rpi" || die "the FAT has no boot/initramfs-rpi"
fat_get "$dtb_name" "$work_dir/$dtb_name" || die "the FAT has no $dtb_name"
fat_get cmdline.txt "$log_dir/cmdline.txt" || die "the FAT has no cmdline.txt"
fat_get config.txt "$log_dir/config.txt"
fat_get usercfg.txt "$log_dir/usercfg.txt"
fat_get aloop.apkovl.tar.gz "$work_dir/aloop.apkovl.tar.gz"
{
  mdir -i "$fat_image" ::
  mdir -i "$fat_image" ::boot
} > "$log_dir/fat-listing.txt" 2>&1

dtb_bootargs=$(fdtget -ts "$work_dir/$dtb_name" /chosen bootargs 2>/dev/null) || dtb_bootargs=$firmware_bootargs_fallback
image_cmdline=$(tr '\r\n' '  ' < "$log_dir/cmdline.txt")
kernel_append=$(printf '%s %s %s %s %s' "$dtb_bootargs" "$image_cmdline" "$console_args" "$unemulated_hardware_args" "$verbosity_args" | tr -s ' ' | sed 's/^ //;s/ $//')
openrc_default_regex=$(default_runlevel_regex)

qemu_args=(
  -M raspi3b -nodefaults -display none -no-reboot
  -kernel "$work_dir/vmlinuz-rpi"
  -initrd "$work_dir/initramfs-rpi"
  -dtb "$work_dir/$dtb_name"
  -append "$kernel_append"
  -drive "if=sd,format=raw,file=$sd_image"
  -serial "file:$pl011_raw"
  -serial "file:$mini_uart_raw"
  -d unimp,guest_errors -D "$log_dir/qemu-unimplemented.log"
)

qemu-system-aarch64 --version | head -n 1 > "$log_dir/qemu-version.txt"
printf '%q ' qemu-system-aarch64 "${qemu_args[@]}" > "$log_dir/qemu-command.txt"
printf '%s\n' "$kernel_append" > "$log_dir/kernel-append.txt"
{
  echo "image: $image_in ($image_bytes bytes, SD card $sd_bytes bytes, FAT at sector $fat_start_sector)"
  echo "qemu: $(cat "$log_dir/qemu-version.txt")"
  echo "kernel append: $kernel_append"
  [ -z "$unemulated_hardware_args" ] || echo "kept out of the guest because QEMU raspi3b cannot emulate it: $unemulated_hardware_args (QEMU bcm2835_powermgt resets the machine on the PM_RSTC write that arms the watchdog and ignores PM_WDOG, so the initramfs watchdog would reset the guest at once)"
  echo "timeout: $boot_timeout_s s, require_prebuilt_root=$require_prebuilt_root"
} | tee "$log_dir/setup.txt"

: > "$pl011_raw"
: > "$mini_uart_raw"
t0_us=${EPOCHREALTIME/./}
qemu-system-aarch64 "${qemu_args[@]}" > "$log_dir/qemu.log" 2>&1 &
qemu_pid=$!
follow_uart "$pl011_raw" > "$pl011_log" &
stamp_pids+=("$!")
follow_uart "$mini_uart_raw" > "$mini_uart_log" &
stamp_pids+=("$!")

outcome=timeout
deadline=$((SECONDS + boot_timeout_s))
while [ "$SECONDS" -lt "$deadline" ]; do
  sleep 2
  if ! kill -0 "$qemu_pid" 2>/dev/null; then
    outcome=qemu-exited
    break
  fi
  if uart_text_has "$aloop_regex"; then
    outcome=aloop-started
    settle_until=$((SECONDS + settle_after_aloop_s))
    [ "$settle_until" -le "$deadline" ] || settle_until=$deadline
    while [ "$SECONDS" -lt "$settle_until" ] && kill -0 "$qemu_pid" 2>/dev/null; do sleep 2; done
    break
  fi
  if uart_text_has "$emergency_regex"; then
    outcome=initramfs-emergency-shell
    sleep 5
    break
  fi
  if uart_text_has "$panic_regex"; then
    outcome=kernel-panic
    sleep 5
    break
  fi
  if uart_text_has "$reboot_regex"; then
    outcome=guest-asked-to-reboot
    sleep 5
    break
  fi
done
stop_qemu
stop_stampers

{
  tag_lines "$pl011_log" pl011
  tag_lines "$mini_uart_log" mini
} | sort -s -n -k1,1 | clean_text > "$merged_log"

{
  echo "seconds from QEMU start (outcome: $outcome, qemu exit status: ${qemu_exit:-none})"
  mark "first kernel line" 'Booting Linux on physical CPU|Linux version [0-9]'
  mark "kernel runs the initramfs /init" 'Run /init as init process'
  mark "Alpine initramfs init" 'Alpine Init [0-9]'
  mark "initramfs: Mounting boot media" 'Mounting boot media'
  mark "initramfs: aloop-root" 'aloop-root:'
  mark "initramfs: installing packages" 'Installing packages to root filesystem'
  mark "apk: first package install" "$apk_install_regex"
  mark "OpenRC starts" 'OpenRC .* is starting up'
  mark "OpenRC default runlevel (1st svc)" "$openrc_default_regex"
  mark "OpenRC: Starting aloop" "$aloop_regex"
} > "$timeline_file"

apk_install_lines=$(grep -cE -- "$apk_install_regex" "$merged_log")
failures=()
grep -qE -- "$aloop_regex" "$merged_log" || failures+=("OpenRC never printed ' * Starting aloop'")
if grep -qE 'ERROR: aloop failed to start|Starting aloop .*\[ !! \]' "$merged_log"; then
  failures+=("OpenRC reported that aloop failed to start")
fi
if [ "$require_prebuilt_root" = 1 ]; then
  grep -q 'aloop-root: prebuilt' "$merged_log" || failures+=("no 'aloop-root: prebuilt' line")
  [ "$apk_install_lines" -eq 0 ] || failures+=("$apk_install_lines apk package-install progress lines: the root was installed from apks")
fi

{
  cat "$timeline_file"
  echo "furthest step: $reached_label"
  echo "apk package-install progress lines: $apk_install_lines"
  grep -m1 'aloop-root:' "$merged_log" | sed 's/^/aloop-root line: /'
  if [ "${#failures[@]}" -eq 0 ]; then
    echo "verdict: PASS"
  else
    printf 'verdict: FAIL: %s\n' "${failures[@]}"
  fi
} | tee "$log_dir/summary.txt"

if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  {
    echo '### Pi 3 image in QEMU raspi3b'
    echo '```'
    cat "$log_dir/summary.txt"
    echo '```'
  } >> "$GITHUB_STEP_SUMMARY"
fi

if [ "${#failures[@]}" -gt 0 ]; then
  echo "---- last 80 lines of $merged_log ----"
  tail -n 80 "$merged_log"
  if [ -s "$log_dir/qemu.log" ]; then
    echo "---- qemu.log ----"
    tail -n 40 "$log_dir/qemu.log"
  fi
  if [ -s "$log_dir/qemu-unimplemented.log" ]; then
    echo "---- last 20 lines of qemu-unimplemented.log ----"
    tail -n 20 "$log_dir/qemu-unimplemented.log"
  fi
  exit 1
fi
exit 0
