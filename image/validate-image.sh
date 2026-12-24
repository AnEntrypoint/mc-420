#!/bin/sh

set -eu
IMG="${1:?usage: validate-image.sh <image>}"
BOARD="${BOARD:-pi4}"
FAIL=0
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/lib-boot-tree.sh"
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/sound-first.sh"
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/pack-apkovl.sh"
board_supports_usb_gadget() {
  case "$1" in
    pi4|pi-cm4|pi-zero2) return 0 ;;
    pi3|pi5) return 1 ;;
    *) return 1 ;;
  esac
}
HERE_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
REPO_DIR="$(CDPATH= cd -- "$HERE_DIR/.." && pwd)"
AUDIO_SETUP="${AUDIO_SETUP:-}"
audio_setup_tool() {
  TABLE="$REPO_DIR/config/audio-setups.conf" sh "$HERE_DIR/audio-setup.sh" "$@"
}
default_audio_setup() {
  case "$1" in
    pi-zero2) echo codec-zero ;;
    *) echo usb ;;
  esac
}
FACTORY_KIT_COUNT=$(ls "$REPO_DIR"/assets/factory-kits/*/kit.json | wc -l)
SETUP="${AUDIO_SETUP:-$(default_audio_setup "$BOARD")}"
elf_needs_met() {
  _root="$1"; _elf="$2"
  for _need in $(readelf -d "$_root/$_elf" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
    case "$_need" in libc.musl-*|ld-musl-*) continue ;; esac
    [ -e "$_root/usr/lib/$_need" ] || [ -e "$_root/lib/$_need" ] || { echo "$_need"; return 1; }
  done
  return 0
}
board_needs_dwc2_host() {
  case "$1" in
    pi3) return 0 ;;
    *) return 1 ;;
  esac
}
note()  { echo "[validate] $*"; }
ok()    { echo "  OK   $*"; }
bad()   { echo "  FAIL $*"; FAIL=1; }

note "image: $IMG ($(du -h "$IMG" | cut -f1))"

validate_apkovl() {
  APKOVL_PATH="$1"
  [ -f "$APKOVL_PATH" ] || { bad "could not locate aloop.apkovl.tar.gz"; return; }
  INV=$(tar -tzf "$APKOVL_PATH" 2>/dev/null || true)
  _gadget=""
  board_supports_usb_gadget "$BOARD" && _gadget=opt/aloop/usb-gadget.sh
  _opi=""
  [ "$BOARD" = opi-prime ] && _opi="etc/local.d/05-pstore.start"
  for p in etc/init.d/sound-prep opt/aloop/rt-tune.sh $_gadget etc/runlevels/sysinit/modloop etc/runlevels/sysinit/hwdrivers \
           etc/init.d/aloop etc/init.d/autoap $_opi etc/aloop.conf etc/aloop-controls.conf \
           etc/runlevels/boot/aloop etc/runlevels/boot/loopback \
           etc/init.d/audio-setup etc/runlevels/boot/audio-setup opt/aloop/audio-setup.sh \
           etc/aloop-audio-setups.conf etc/aloop-audio-setup etc/aloop-board \
           etc/init.d/stage-firewall etc/runlevels/default/stage-firewall etc/aloop-stage-firewall.nft \
           etc/init.d/net-idle etc/runlevels/default/net-idle opt/aloop/net-idle.sh \
           etc/init.d/aloop-portal etc/runlevels/default/aloop-portal opt/aloop/aloop-portal opt/aloop/web/assets.tsv \
           usr/sbin/nft usr/bin/amixer usr/bin/chrt etc/local.d/90-boot-done.start; do
    echo "$INV" | grep -q "$p" && ok "apkovl: $p" || bad "apkovl missing: $p"
  done
  echo "$INV" | grep -q 'etc/init.d/aloop-wdt' && bad "apkovl still carries the busybox aloop-wdt service, which feeds while aloop hangs" || ok "apkovl: no blind watchdog feeder service"
  SVC="$(mktemp -d)"
  tar -xzf "$APKOVL_PATH" -C "$SVC" 2>/dev/null || true
  for _s in aloop autoap net-idle aloop-portal; do
    grep -q '^supervisor=supervise-daemon$' "$SVC/etc/init.d/$_s" 2>/dev/null && ok "service $_s is supervised (respawned when it dies)" \
      || bad "service $_s is not supervised: OpenRC's default start-stop-daemon never respawns it"
  done
  grep -q '^healthcheck()' "$SVC/etc/init.d/aloop" 2>/dev/null && ok "aloop has a health check" || bad "aloop has no health check"
  grep -q 'ALOOP_SHARED_POOL=' "$SVC/etc/init.d/aloop" 2>/dev/null && ok "aloop's sample pool lives in shared memory across a respawn" || bad "aloop service does not set ALOOP_SHARED_POOL"
  grep -q '^respawn_delay=0' "$SVC/etc/init.d/aloop" 2>/dev/null && bad "respawn_delay=0 makes supervise-daemon refuse to start" || ok "aloop service has no respawn_delay=0"
  grep -q '^hardware_watchdog = /dev/watchdog' "$SVC/etc/aloop.conf" 2>/dev/null && ok "aloop feeds the hardware watchdog" || bad "aloop.conf does not enable hardware_watchdog"
  grep -q 'Match LocalAddress 192.168.4.0/24' "$SVC/etc/ssh/sshd_config.d/aloop-debug.conf" 2>/dev/null && ok "sshd refuses logins on the Wi-Fi subnet" || bad "sshd accepts root password logins on the Wi-Fi subnet"
  _published=$(sed -n 's/^constexpr const char\* kPublishedRootHash = "\(.*\)";$/\1/p' "$(dirname "$0")/../src/storage/device_password.h")
  [ -n "$_published" ] && [ "$(grep '^root:' "$SVC/etc/shadow" 2>/dev/null | cut -d: -f2)" = "$_published" ] && ok "root starts with the default password, which the Access page changes" || bad "the root password of the image is not the published default"
  grep -qE '^[[:space:]]*token[[:space:]]*=' "$SVC/etc/aloop.conf" 2>/dev/null && bad "the image ships a remote token" || ok "no remote token in the image: each device makes its own"
  find "$SVC" -name 'ssh_host_*' | grep -q . && bad "the image ships an SSH host key" || ok "no SSH host key in the image: each device makes its own"
  grep -q 'iifname "wlan0" udp dport 4446 drop' "$SVC/etc/aloop-stage-firewall.nft" 2>/dev/null && grep -q 'iifname "wlan0" tcp dport 22 drop' "$SVC/etc/aloop-stage-firewall.nft" \
    && ok "stage firewall drops SSH and the UDP control port on wlan0" || bad "stage firewall ruleset is missing a wlan0 drop"
  for _t in usr/sbin/nft usr/bin/amixer usr/bin/chrt; do
    if [ -f "$SVC/$_t" ]; then
      _miss=$(elf_needs_met "$SVC" "$_t") && ok "$_t finds every library it needs in the apkovl" || bad "$_t needs $_miss, which the apkovl lacks"
    fi
  done
  [ "$(cat "$SVC/etc/aloop-board" 2>/dev/null)" = "$BOARD" ] && ok "apkovl names its board ($BOARD)" || bad "etc/aloop-board is not $BOARD"
  [ "$(cat "$SVC/etc/aloop-audio-setup" 2>/dev/null)" = "$SETUP" ] && ok "apkovl audio setup is $SETUP" || bad "etc/aloop-audio-setup is not $SETUP"
  grep -q '^address=/#/192.168.4.1$' "$SVC/etc/aloop-net/dnsmasq.conf" 2>/dev/null && ok "every name on the access point leads to the portal" || bad "dnsmasq does not answer every name with the portal"
  if command -v file >/dev/null; then
    case "$(file -b "$SVC/opt/aloop/aloop-portal" 2>/dev/null)" in
      *aarch64*"statically linked"*) ok "aloop-portal is a static aarch64 ELF" ;;
      *) bad "aloop-portal is not a static aarch64 ELF: $(file -b "$SVC/opt/aloop/aloop-portal" 2>&1)" ;;
    esac
  fi
  TABLE="$SVC/etc/aloop-audio-setups.conf" sh "$HERE_DIR/audio-setup.sh" suits "$SETUP" "$BOARD" && ok "audio setup $SETUP is a row for $BOARD in the shipped table" \
    || bad "audio setup $SETUP has no row for $BOARD in the shipped table"
  rm -rf "$SVC"
  apkovl_packed_twice "$APKOVL_PATH" && bad "apkovl: packed twice: $_twice" || ok "apkovl: every file is packed once"
  _wait=$(sound_waits_for_network "$APKOVL_PATH") && bad "apkovl: $_wait" || ok "apkovl: aloop starts before networking and sshd"
  _late=$(sound_starts_late "$APKOVL_PATH") && bad "apkovl: $_late" || ok "apkovl: the sound starts in the boot runlevel, ahead of local"
  if echo "$INV" | grep -q 'opt/aloop/aloop$'; then
    ok "apkovl: aloop binary present"
    ARCHTMP="$(mktemp -d)"
    tar -xzf "$APKOVL_PATH" -C "$ARCHTMP" 2>/dev/null || true
    BINPATH=$(find "$ARCHTMP" -path '*opt/aloop/aloop' -type f 2>/dev/null | head -n1)
    if [ -n "$BINPATH" ] && command -v file >/dev/null; then
      ARCH_DESC=$(file -b "$BINPATH")
      case "$ARCH_DESC" in
        *aarch64*|*"ARM aarch64"*) ok "aloop binary is aarch64 ELF ($ARCH_DESC)";;
        *) bad "aloop binary is NOT aarch64: $ARCH_DESC";;
      esac
    elif [ -z "$BINPATH" ]; then
      note "  (arch check skipped: binary not extractable for file(1))"
    else
      note "  (arch check skipped: file(1) unavailable)"
    fi
    rm -rf "$ARCHTMP"
  else
    echo "  WARN apkovl has NO aloop binary (layout-only build — set ALOOP_BIN)"
  fi
  echo "$INV" | grep -q 'effects/user' && ok "apkovl: /effects/user dir present" \
    || bad "apkovl missing /effects/user (user LV2 drop dir)"

  echo "[validate] boot-lint: runtime path references -> apkovl contents"
  LINT="$(mktemp -d)"; tar -xzf "$APKOVL_PATH" -C "$LINT" 2>/dev/null || true
  has() { [ -e "$LINT/$1" ] || [ -e "$LINT/./$1" ]; }
  for p in etc/aloop.conf etc/aloop-controls.conf \
           etc/aloop-net/hostapd.conf etc/aloop-net/wpa_supplicant.conf etc/aloop-net/dnsmasq.conf \
           opt/aloop/autoap.sh effects/user; do
    if has "$p"; then ok "boot-lint: /$p referenced and present"
    else bad "boot-lint: /$p is referenced by the runtime but MISSING from the apkovl"; fi
  done
  ACONF=$(grep -oE 'CONF_DIR:-[^}]*' "$LINT/opt/aloop/autoap.sh" 2>/dev/null | sed 's/CONF_DIR:-//' || true)
  if [ -n "$ACONF" ]; then
    REL="${ACONF#/}"
    if has "$REL"; then ok "boot-lint: autoap CONF_DIR default ($ACONF) exists in the apkovl"
    else bad "boot-lint: autoap CONF_DIR default ($ACONF) does NOT exist in the apkovl"; fi
  fi
  rm -rf "$LINT"
}

if [ "$BOARD" = "opi-prime" ]; then
  command -v losetup >/dev/null || { echo "losetup required"; exit 2; }
  command -v sfdisk  >/dev/null || { echo "fdisk/sfdisk required"; exit 2; }

  UBOOT_MAGIC=$(dd if="$IMG" bs=1 skip=8196 count=8 2>/dev/null || true)
  if [ "$UBOOT_MAGIC" = "eGON.BT0" ]; then
    ok "U-Boot SPL eGON magic present at the raw sector-8KiB offset"
  else
    bad "no eGON.BT0 SPL magic at offset 8KiB -- U-Boot region looks empty or misplaced"
  fi

  PARTLINE=$(sfdisk -d "$IMG" 2>/dev/null | grep -E 'type=83' || true)
  if [ -n "$PARTLINE" ]; then ok "ext4 (type 83) root partition present: $PARTLINE"
  else bad "no Linux (type 83) root partition in the MBR"; fi

  PART_START=$(sfdisk -d "$IMG" 2>/dev/null | awk '/img[0-9]* :/{print $4}' | head -n1 | tr -d ',')
  [ -n "$PART_START" ] || { bad "could not read the root partition's start sector"; PART_START=2048; }
  OFF=$((PART_START * 512))

  MNT="$(mktemp -d)"
  LOOP=$(sudo losetup --show -f -o "$OFF" "$IMG" 2>/dev/null || true)
  if [ -z "$LOOP" ]; then
    bad "could not attach a loop device to the root partition (needs real root -- run in CI)"
  else
    if sudo mount -o ro "$LOOP" "$MNT" 2>/dev/null; then
      ok "ext4 root partition mounts and is readable"
      grep -q 'isolcpus' "$MNT/boot/boot.cmd" 2>/dev/null && ok "boot.cmd sets isolcpus (RT core isolation)" \
        || bad "boot.cmd missing or without isolcpus tuning"
      [ -f "$MNT/boot/initramfs-opi" ] && ok "boot file: initramfs-opi (Alpine diskless initramfs)" || bad "missing boot file: initramfs-opi"
      sudo cat "$MNT/boot/initramfs-opi" | gzip -dc 2>/dev/null | grep -aq '^self_recover() {' && ok "initramfs-opi reboots on a failed boot step" || bad "initramfs-opi still ends in a shell on a failed boot step"
      sudo cat "$MNT/boot/initramfs-opi" | gzip -dc 2>/dev/null | grep -aq '^aloop_mount_prebuilt_root() {' && ok "initramfs-opi mounts the prebuilt root instead of installing packages" || bad "initramfs-opi cannot mount the prebuilt root"
      grep -qw "$PREBUILT_ROOT_ARG" "$MNT/boot/boot.cmd" 2>/dev/null && ok "boot.cmd boots the prebuilt root ($PREBUILT_ROOT_ARG)" || bad "boot.cmd has no $PREBUILT_ROOT_ARG"
      check_prebuilt_root "$MNT/$PREBUILT_ROOT_NAME" "$MNT/aloop.apkovl.tar.gz" "this image's overlay"
      [ "$(dd if="$MNT/boot/modloop-opi" bs=1 count=4 2>/dev/null)" = "hsqs" ] && ok "boot file: modloop-opi is squashfs (kernel modules)" \
        || bad "missing or non-squashfs boot file: modloop-opi"
      unsquashfs -l "$MNT/boot/modloop-opi" 2>/dev/null | grep -q '^squashfs-root/modules/[^/]*/modules.dep$' \
        && ok "modloop-opi holds modules/<kernel>/modules.dep (the path Alpine's modloop service mounts)" \
        || bad "modloop-opi lacks modules/<kernel>/modules.dep at its root -- Alpine's modloop service will find no kernel modules and no network driver"
      [ -f "$MNT/apks/aarch64/APKINDEX.tar.gz" ] && ok "Alpine apks repository present" || bad "missing apks/aarch64/APKINDEX.tar.gz"
      [ -f "$MNT/.boot_repository" ] && ok "boot repository marker present" || bad "missing .boot_repository (Alpine init cannot find apks)"
      if [ -f "$MNT/boot/boot.scr" ]; then
        ok "boot file: boot.scr (mkimage-compiled, the real Armbian bootcmd entry point)"
        BOOTSCR_MAGIC=$(dd if="$MNT/boot/boot.scr" bs=1 count=4 2>/dev/null | od -An -tx1 | tr -d ' ')
        [ "$BOOTSCR_MAGIC" = "27051956" ] && ok "boot.scr has a valid mkimage magic header" \
          || bad "boot.scr magic is '$BOOTSCR_MAGIC', expected 27051956 (mkimage header) -- not a real compiled script"
      else
        bad "missing boot file: boot.scr -- Armbian's compiled bootcmd will find nothing to source and reset (the real root cause of the live pre-boot cycling bug this session diagnosed)"
      fi
      find "$MNT/boot" -iname 'sun50i-h5-orangepi-prime.dtb' 2>/dev/null | grep -q . \
        && ok "boot file: sun50i-h5-orangepi-prime.dtb" || bad "missing sun50i-h5-orangepi-prime.dtb"
      grep -aq 'ramoops' "$MNT/boot/sun50i-h5-orangepi-prime.dtb" && ok "dtb reserves the ramoops region (pstore)" || bad "dtb has no ramoops reserved-memory node"
      _kits=$(ls "$MNT"/factory-kits/*/kit.json 2>/dev/null | wc -l)
      [ "$_kits" = "$FACTORY_KIT_COUNT" ] && ok "factory-kits holds all $FACTORY_KIT_COUNT drum kits" || bad "factory-kits holds $_kits of the $FACTORY_KIT_COUNT drum kits"
      [ -f "$MNT/aloop.apkovl.tar.gz" ] && ok "boot file: aloop.apkovl.tar.gz" || bad "missing boot file: aloop.apkovl.tar.gz"
      [ -f "$MNT/aloop.apkovl.tar.gz" ] && validate_apkovl "$MNT/aloop.apkovl.tar.gz"
      sudo umount "$MNT"
    else
      bad "could not mount the ext4 root partition"
    fi
    sudo losetup -d "$LOOP"
  fi
  rm -rf "$MNT"
else
  command -v mdir   >/dev/null || { echo "mtools required"; exit 2; }
  command -v sfdisk >/dev/null || { echo "fdisk/sfdisk required"; exit 2; }

  PARTLINE=$(sfdisk -d "$IMG" 2>/dev/null | grep -E 'type=(c|0c)' || true)
  if [ -n "$PARTLINE" ]; then ok "FAT32-LBA partition present: $PARTLINE"
  else bad "no FAT32-LBA (type 0c) partition in the MBR"; fi
  echo "$PARTLINE" | grep -q 'bootable' && ok "partition is bootable" || note "  (note: bootable flag not set — Pi firmware does not require it)"

  OFF=$((2048 * 512))
  MT="$(mktemp)"; printf 'drive z: file="%s" offset=%s\n' "$IMG" "$OFF" > "$MT"
  export MTOOLSRC="$MT"

  LIST=$(mdir -/ -b z: 2>/dev/null || true)
  [ -n "$LIST" ] && ok "FAT partition is readable" || bad "cannot read the FAT partition"

  for f in config.txt cmdline.txt aloop.apkovl.tar.gz; do
    if echo "$LIST" | grep -qi "/$f\$\|^z:/$f\$\|$f"; then ok "boot file: $f"
    else bad "missing boot file: $f"; fi
  done
  _kits=$(echo "$LIST" | grep -ci 'factory-kits/.*/kit.json$' || true)
  [ "$_kits" = "$FACTORY_KIT_COUNT" ] && ok "factory-kits holds all $FACTORY_KIT_COUNT drum kits" || bad "factory-kits holds $_kits of the $FACTORY_KIT_COUNT drum kits"
  if echo "$LIST" | grep -qiE 'start4?\.elf|bcm27[01].|kernel8?\.img|vmlinuz|boot/'; then
    ok "Pi firmware/kernel present"
  else bad "no Pi firmware/kernel (start*.elf / kernel*.img / bcm27xx dtb)"; fi

  CFG=$(mtype z:usercfg.txt 2>/dev/null || true)
  if board_supports_usb_gadget "$BOARD"; then
    echo "$CFG" | grep -q 'dwc2' && echo "$CFG" | grep -q 'peripheral' \
      && ok "usercfg.txt sets dwc2 peripheral (f_uac2 gadget mode)" \
      || bad "usercfg.txt missing dwc2 dr_mode=peripheral"
  else
    echo "$CFG" | grep -q 'peripheral' \
      && bad "BOARD=$BOARD has no USB-OTG peripheral controller but usercfg.txt still sets dwc2 peripheral" \
      || ok "usercfg.txt omits dwc2 peripheral mode (BOARD=$BOARD has no USB-OTG peripheral controller)"
    if board_needs_dwc2_host "$BOARD"; then
      echo "$CFG" | grep -q 'dtoverlay=dwc2,dr_mode=host' \
        && ok "usercfg.txt sets dwc2 host mode (no FIQ dwc_otg driver on BOARD=$BOARD)" \
        || bad "BOARD=$BOARD usercfg.txt missing dtoverlay=dwc2,dr_mode=host"
    else
      echo "$CFG" | grep -q 'dwc2' \
        && bad "BOARD=$BOARD usercfg.txt sets dwc2 but this board needs neither gadget nor host overlay" \
        || ok "usercfg.txt omits dwc2 (BOARD=$BOARD)"
    fi
  fi
  echo "$CFG" | grep -q '^dtoverlay=disable-bt' && bad "usercfg.txt turns the Bluetooth radio off" || ok "usercfg.txt leaves the Bluetooth radio on"
  echo "$CFG" | grep -q '^include audio.txt$' && ok "usercfg.txt includes audio.txt (the audio setup's overlays)" || bad "usercfg.txt does not include audio.txt"
  echo "$CFG" | grep -q '^dtparam=eth_led0=4$' && echo "$CFG" | grep -q '^dtparam=eth_led1=4$' && ok "Ethernet LEDs off" || bad "Ethernet LEDs left on"
  echo "$CFG" | grep -q '^dtparam=eth_max_speed=100$' && ok "SD image links Ethernet at 100 Mb/s" || bad "SD image leaves Ethernet at gigabit"
  case "$BOARD" in
    pi-zero2) _fw="bootcode.bin start.elf fixup.dat bcm2710-rpi-zero-2-w.dtb" ;;
    pi3) _fw="bootcode.bin start.elf fixup.dat" ;;
    pi4) _fw="start4.elf fixup4.dat bcm2711-rpi-4-b.dtb" ;;
    pi5) _fw="bcm2712-rpi-5-b.dtb kernel_2712.img initramfs-rpi-2712 modloop-rpi-2712" ;;
    *) _fw="" ;;
  esac
  for _f in $_fw; do
    echo "$LIST" | grep -qi "^z:/$_f\$\|/$_f\$" && ok "BOARD=$BOARD boot file: $_f" || bad "BOARD=$BOARD boot file missing: $_f"
  done
  if [ -f "$HERE_DIR/check-rt-kernel.sh" ]; then
    RTK="$(mktemp -d)"
    mcopy -n -s z:/boot "$RTK/" 2>/dev/null || true
    mcopy -n z:/kernel_2712.img "$RTK/" 2>/dev/null || true
    if _rt=$(sh "$HERE_DIR/check-rt-kernel.sh" "$RTK" 2>&1); then
      echo "$_rt" | while read -r _l; do ok "PREEMPT_RT boot set: $_l"; done
    else
      bad "the image's kernel is not the pinned PREEMPT_RT kernel: $_rt"
    fi
    rm -rf "$RTK"
  fi
  _want_audio=$(audio_setup_tool config-lines "$SETUP" 2>/dev/null || true)
  _have_audio=$(mtype z:audio.txt 2>/dev/null | tr -d '\r' || true)
  [ "$_want_audio" = "$_have_audio" ] && ok "audio.txt holds the overlays of setup $SETUP" || bad "audio.txt is '$_have_audio', setup $SETUP wants '$_want_audio'"
  [ "$(mtype z:audio-setup.txt 2>/dev/null | tr -d '\r\n')" = "$SETUP" ] && ok "audio-setup.txt names $SETUP" || bad "audio-setup.txt does not name $SETUP"
  for _ov in $(printf '%s\n' "$_want_audio" | sed -n 's/^dtoverlay=\([^,]*\).*/\1/p'); do
    echo "$LIST" | grep -qi "overlays/$_ov.dtbo\$" && ok "overlay $_ov.dtbo ships for setup $SETUP" || bad "overlay $_ov.dtbo is missing for setup $SETUP"
  done
  CMD=$(mtype z:cmdline.txt 2>/dev/null || true)
  CMDNL=$(mtype z:cmdline.txt 2>/dev/null | tr -cd '\n' | wc -c | tr -d ' ')
  if [ "${CMDNL:-0}" -le 1 ]; then
    ok "cmdline.txt is a single line (no embedded newline — firmware reads line 1 only)"
  else
    bad "cmdline.txt has $CMDNL newlines — embedded newline truncates the kernel cmdline (isolcpus etc. dropped)"
  fi
  echo "$CMD" | grep -q 'panic=10' && ok "cmdline.txt reboots after a kernel panic" \
    || bad "cmdline.txt has no panic= -- a panic would wait for a power cycle"
  if [ "$BOARD" = pi5 ]; then
    mtype z:boot/initramfs-rpi-2712 2>/dev/null | gzip -dc 2>/dev/null | grep -aq '^self_recover() {' \
      && ok "initramfs-rpi-2712 reboots on a failed boot step" || bad "initramfs-rpi-2712 still ends in a shell on a failed boot step"
    echo "$CFG" | grep -q '^kernel=kernel_2712.img$' && ok "usercfg.txt boots the bcm2712 kernel on a Pi 5" || bad "usercfg.txt has no [pi5] kernel_2712.img"
  fi
  mtype z:boot/initramfs-rpi 2>/dev/null | gzip -dc 2>/dev/null | grep -aq '^self_recover() {' \
    && ok "initramfs reboots on a failed boot step" || bad "initramfs still ends in a shell on a failed boot step"
  echo "$CMD" | grep -q 'isolcpus' && ok "cmdline.txt has isolcpus (RT core isolation)" \
    || bad "cmdline.txt missing isolcpus tuning"

  echo "$CMD" | grep -qw "$PREBUILT_ROOT_ARG" && ok "cmdline.txt boots the prebuilt root ($PREBUILT_ROOT_ARG)" || bad "cmdline.txt has no $PREBUILT_ROOT_ARG"
  mtype z:boot/initramfs-rpi 2>/dev/null | gzip -dc 2>/dev/null | grep -aq '^aloop_mount_prebuilt_root() {' \
    && ok "initramfs mounts the prebuilt root instead of installing packages" || bad "initramfs cannot mount the prebuilt root"

  OVLTMP="$(mktemp -d)"
  mcopy z:aloop.apkovl.tar.gz "$OVLTMP/o.tar.gz" 2>/dev/null || true
  validate_apkovl "$OVLTMP/o.tar.gz"
  mcopy z:$PREBUILT_ROOT_NAME "$OVLTMP/$PREBUILT_ROOT_NAME" 2>/dev/null || true
  if mtype z:pieeprom.sig >/dev/null 2>&1 || mtype z:pieeprom.upd >/dev/null 2>&1 || mtype z:recovery.bin >/dev/null 2>&1; then
    bad "the image would flash the bootloader EEPROM without being asked"
  else
    ok "the image flashes no bootloader EEPROM by itself"
  fi
  if board_offers_bootloader_update "$BOARD"; then
    mcopy -n -s z:/bootloader-update "$OVLTMP/" 2>/dev/null || true
    [ -s "$OVLTMP/bootloader-update/replaces.conf" ] && [ "$(sha256sum "$OVLTMP/bootloader-update/pieeprom.upd" 2>/dev/null | cut -d' ' -f1)" = "$(head -n1 "$OVLTMP/bootloader-update/pieeprom.sig" 2>/dev/null)" ] \
      && ok "bootloader-update/ offers a boot watchdog bootloader that matches its signature" || bad "bootloader-update/ is missing or does not match its signature"
    tar -tzf "$OVLTMP/o.tar.gz" 2>/dev/null | grep -q 'opt/aloop/bootloader-update.sh$' && ok "apkovl has bootloader-update.sh" || bad "apkovl lacks bootloader-update.sh"
  fi
  check_prebuilt_root "$OVLTMP/$PREBUILT_ROOT_NAME" "$OVLTMP/o.tar.gz" "this image's overlay"
  rm -f "$MT"; rm -rf "$OVLTMP"
fi

echo ""
if [ "$FAIL" -eq 0 ]; then note "IMAGE VALID — structurally flashable (on-hardware boot = HARDWARE-TESTS.md)"; else note "IMAGE INVALID — see FAILs above"; fi
exit "$FAIL"
