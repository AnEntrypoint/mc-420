#!/bin/sh

set -eu
DIR="${1:?usage: validate-netboot.sh <netboot-root-dir>}"
BOARD="${BOARD:-pi4}"
FAIL=0
HERE_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
. "$HERE_DIR/lib-boot-tree.sh"
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/sound-first.sh"
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/pack-apkovl.sh"
note() { echo "[validate-netboot] $*"; }
ok()   { echo "  OK   $*"; }
bad()  { echo "  FAIL $*"; FAIL=1; }

[ -d "$DIR" ] || { echo "not a directory: $DIR"; exit 2; }
if [ "$BOARD" = "opi-prime" ]; then
  echo "[validate-netboot] BOARD=opi-prime has no netboot path (opi-netboot-feasibility: Allwinner's BootROM has no Pi-style native TFTP/HTTP netboot firmware) -- nothing to validate here"
  exit 0
fi
note "netboot root: $DIR ($(du -sh "$DIR" | cut -f1))"

_fw="$(board_firmware_names "$BOARD")"
for f in $_fw; do
  [ -f "$DIR/$f" ] && ok "firmware: $f" || bad "missing Pi firmware file: $f"
done

for f in boot/vmlinuz-rpi boot/initramfs-rpi boot/modloop-rpi; do
  [ -f "$DIR/$f" ] && ok "kernel payload: $f" || bad "missing kernel payload: $f"
done

if [ -f "$DIR/config.txt" ]; then
  ok "config.txt present"
  grep -q 'include usercfg.txt' "$DIR/config.txt" && ok "config.txt includes usercfg.txt" \
    || bad "config.txt does not include usercfg.txt"
else bad "missing config.txt"; fi

if [ -f "$DIR/usercfg.txt" ]; then
  CFG=$(cat "$DIR/usercfg.txt")
  if board_supports_usb_gadget "$BOARD"; then
    echo "$CFG" | grep -q 'dwc2' && echo "$CFG" | grep -q 'peripheral' \
      && ok "usercfg.txt sets dwc2 peripheral (f_uac2 gadget)" \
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
  echo "$CFG" | grep -q 'enable_uart=1' && ok "usercfg.txt keeps serial console (enable_uart=1)" \
    || bad "usercfg.txt missing enable_uart=1 (serial debug parity)"
  echo "$CFG" | grep -q '^include audio.txt$' && [ -f "$DIR/audio.txt" ] && ok "usercfg.txt includes audio.txt, which is present" || bad "audio.txt is missing or not included"
  echo "$CFG" | grep -q 'eth_max_speed' && bad "the netboot root slows Ethernet, which carries its whole boot" || ok "the netboot root keeps Ethernet at full speed"
else bad "missing usercfg.txt"; fi

if [ -f "$DIR/cmdline.txt" ]; then
  CMD=$(cat "$DIR/cmdline.txt")
  NL=$(tr -cd '\n' < "$DIR/cmdline.txt" | wc -c | tr -d ' ')
  if [ "$NL" -le 1 ]; then
    ok "cmdline.txt is a single line (no embedded newline — Pi firmware reads line 1 only)"
  else
    bad "cmdline.txt has $NL newlines — embedded newline truncates the kernel cmdline (ip=dhcp etc. dropped)"
  fi
  echo "$CMD" | grep -q 'panic=10' && ok "cmdline.txt reboots after a kernel panic" \
    || bad "cmdline.txt has no panic= -- a panic would wait for a power cycle"
  if [ "$BOARD" = pi5 ]; then
    echo "$CMD" | grep -q 'modloop=[^ ]*/boot/modloop-rpi-2712' && [ -f "$DIR/boot/modloop-rpi-2712" ] && [ -f "$DIR/kernel_2712.img" ] \
      && ok "a netbooted Pi 5 boots kernel_2712.img and fetches its own modloop" || bad "the Pi 5 root lacks kernel_2712.img or its modloop-rpi-2712 cmdline"
    gzip -dc "$DIR/boot/initramfs-rpi-2712" 2>/dev/null | grep -aq '^self_recover() {' \
      && ok "initramfs-rpi-2712 reboots on a failed boot step" || bad "initramfs-rpi-2712 still ends in a shell on a failed boot step"
  fi
  gzip -dc "$DIR/boot/initramfs-rpi" 2>/dev/null | grep -aq '^self_recover() {' \
    && ok "initramfs reboots on a failed boot step" || bad "initramfs still ends in a shell on a failed boot step"
  echo "$CMD" | grep -q 'isolcpus' && ok "cmdline.txt has isolcpus (RT core isolation)" \
    || bad "cmdline.txt missing isolcpus tuning"
  if echo "$CMD" | grep -qE 'ip=[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+'; then
    ok "cmdline.txt pins a static ip= (initramfs NIC bring-up without userspace udhcpc)"
    echo "$CMD" | grep -qE 'ip=[0-9.]+:[0-9.]*:[0-9.]+:' \
      && bad "cmdline.txt ip= names a gateway: a kernel with IP_PNP sets that route first, then Alpine init's own 'ip route add' fails with 'File exists' and waits in its emergency shell" \
      || ok "cmdline.txt ip= names no gateway (init's route add cannot collide with the kernel's)"
  elif echo "$CMD" | grep -q 'ip=dhcp'; then
    ok "cmdline.txt has ip=dhcp (initramfs NIC bring-up for netboot)"
  else
    bad "cmdline.txt has no ip= for the initramfs — diskless initramfs will not reach the network"
  fi
else bad "missing cmdline.txt"; fi

_kits=$(tar -tf "$DIR/factory-kits.tar" 2>/dev/null | grep -c '/kit.json$' || true)
[ "$_kits" = 5 ] && ok "factory-kits.tar holds the five drum kits" || bad "factory-kits.tar holds $_kits of the five drum kits"

if [ -f "$DIR/cmdline.txt" ]; then
  grep -q "aloop_root=http://[^ ]*/$PREBUILT_ROOT_NAME" "$DIR/cmdline.txt" && ok "cmdline.txt fetches the prebuilt root over HTTP" || bad "cmdline.txt has no aloop_root=http://.../$PREBUILT_ROOT_NAME"
  [ "$(grep -o 'aloop_root=' "$DIR/cmdline.txt" | wc -l)" = 1 ] && ok "cmdline.txt names one root" || bad "cmdline.txt names more than one aloop_root"
fi
gzip -dc "$DIR/boot/initramfs-rpi" 2>/dev/null | grep -aq '^aloop_mount_prebuilt_root() {' \
  && ok "initramfs mounts the prebuilt root instead of installing packages" || bad "initramfs cannot mount the prebuilt root"
gzip -dc "$DIR/boot/initramfs-rpi" 2>/dev/null | grep -aqF 'aloop_everything_comes_from_the_network || $MOCK nlplug-findfs ' \
  && ok "initramfs does not search USB and SD for a boot medium when everything comes from the network" || bad "initramfs waits 6 s for a boot medium that a netbooted board does not have"
check_prebuilt_root "$DIR/$PREBUILT_ROOT_NAME" "$DIR/aloop.apkovl.tar.gz" "the served overlay"

if [ -f "$DIR/aloop.apkovl.tar.gz" ]; then
  ok "apkovl present in netboot root (fetchable over TFTP)"
  INV=$(tar -tzf "$DIR/aloop.apkovl.tar.gz" 2>/dev/null || true)
  _gadget=""
  board_supports_usb_gadget "$BOARD" && _gadget=opt/aloop/usb-gadget.sh
  for p in etc/init.d/sound-prep opt/aloop/rt-tune.sh $_gadget etc/runlevels/sysinit/modloop etc/runlevels/sysinit/hwdrivers \
           etc/init.d/aloop etc/init.d/autoap etc/aloop.conf \
           etc/aloop-net/dnsmasq.conf opt/aloop/autoap.sh \
           effects/home effects/user etc/runlevels/boot/aloop \
           etc/init.d/audio-setup etc/init.d/stage-firewall etc/init.d/net-idle \
           etc/init.d/aloop-portal etc/runlevels/default/aloop-portal opt/aloop/aloop-portal opt/aloop/web/assets.tsv \
           etc/aloop-audio-setups.conf etc/aloop-audio-setup usr/sbin/nft usr/bin/amixer usr/bin/chrt; do
    echo "$INV" | grep -q "$p" && ok "apkovl: $p" || bad "apkovl missing: $p"
  done
  apkovl_packed_twice "$DIR/aloop.apkovl.tar.gz" && bad "apkovl: packed twice: $_twice" || ok "apkovl: every file is packed once"
  _wait=$(sound_waits_for_network "$DIR/aloop.apkovl.tar.gz") && bad "apkovl: $_wait" || ok "apkovl: aloop starts before networking and sshd"
  _late=$(sound_starts_late "$DIR/aloop.apkovl.tar.gz") && bad "apkovl: $_late" || ok "apkovl: the sound starts in the boot runlevel, ahead of local"
  echo "$INV" | grep -q 'opt/aloop/aloop$' \
    && ok "apkovl: aloop binary present" \
    || echo "  WARN apkovl has NO aloop binary (layout-only build — set ALOOP_BIN)"
  echo "$INV" | grep -q 'effects/home/.*\.lv2' \
    && ok "apkovl: home-FX LV2 present" \
    || echo "  WARN apkovl has NO home-FX LV2 (layout-only build — set LV2_DIR)"
  if echo "$INV" | grep -q 'opt/aloop/aloop$'; then
    for lib in usr/lib/libasound.so.2 usr/lib/liblilv-0.so.0 usr/lib/libserd-0.so.0 \
               usr/lib/libsord-0.so.0 usr/lib/libsratom-0.so.0 usr/lib/libzix-0.so.0 \
               usr/lib/libstdc++.so.6 usr/lib/libgcc_s.so.1; do
      echo "$INV" | grep -q "$lib" && ok "apkovl: $lib" \
        || bad "apkovl missing $lib — aloop binary is present but WILL FAIL TO START (no alsa-lib/lilv/libstdc++ on device)"
    done
  fi
else
  bad "aloop.apkovl.tar.gz missing from the netboot root — the device would boot with no identity"
fi

echo ""
if [ "$FAIL" -eq 0 ]; then note "NETBOOT ROOT VALID — structurally TFTP-serviceable (on-Pi boot = docs/NETBOOT.md)"; else note "NETBOOT ROOT INVALID — see FAILs above"; fi
exit "$FAIL"
