#!/bin/sh

ALPINE_VERSION="${ALPINE_VERSION:-3.20.3}"
ALPINE_BRANCH="${ALPINE_BRANCH:-v3.20}"
ARCH="${ARCH:-aarch64}"
BOARD="${BOARD:-pi4}"

board_supports_usb_gadget() {
  case "$1" in
    pi4|pi-cm4|pi-zero2) return 0 ;;
    pi3|pi5) return 1 ;;
    *) return 1 ;;
  esac
}

board_needs_dwc2_host() {
  case "$1" in
    pi3) return 0 ;;
    *) return 1 ;;
  esac
}

board_wifi_irq_name() {
  case "$1" in
    pi3|pi4|pi5|pi-zero2) echo "brcmfmac" ;;
    *) echo "" ;;
  esac
}

board_firmware_names() {
  case "$1" in
    pi3) echo "bootcode.bin start.elf fixup.dat bcm2837-rpi-3-b-plus.dtb" ;;
    pi-zero2) echo "bootcode.bin start.elf fixup.dat bcm2710-rpi-zero-2-w.dtb" ;;
    pi5) echo "bcm2712-rpi-5-b.dtb kernel_2712.img boot/initramfs-rpi-2712 boot/modloop-rpi-2712" ;;
    *)   echo "bootcode.bin start4.elf fixup4.dat bcm2711-rpi-4-b.dtb" ;;
  esac
}

board_default_audio_setup() {
  case "$1" in
    pi-zero2) echo "codec-zero" ;;
    *) echo "usb" ;;
  esac
}

audio_setup_of_build() {
  echo "${AUDIO_SETUP:-$(board_default_audio_setup "$BOARD")}"
}

audio_setup_tool() {
  TABLE="$ROOT/config/audio-setups.conf" sh "$ROOT/image/audio-setup.sh" "$@"
}

board_has_bluetooth_midi() {
  case "$1" in pi3|pi4|pi5|pi-cm4|pi-zero2) return 0 ;; *) return 1 ;; esac
}

board_offers_bootloader_update() {
  case "$1" in pi4|pi5) return 0 ;; *) return 1 ;; esac
}

PREBUILT_ROOT_NAME=aloop-root.sqfs
PREBUILT_ROOT_ARG="aloop_root=$PREBUILT_ROOT_NAME"

boot_tree_root() {
  case "${PREBUILT_ROOT:-build}" in
    build) sh "$ROOT/image/build-root.sh" "$1" "$1/$PREBUILT_ROOT_NAME" ;;
    none)
      rm -f "$1/$PREBUILT_ROOT_NAME"
      echo "[boot-tree] PREBUILT_ROOT=none: no prebuilt root, the initramfs installs the packages at every boot" ;;
    *)
      cp "$PREBUILT_ROOT" "$1/$PREBUILT_ROOT_NAME"
      echo "[boot-tree] prebuilt root from $PREBUILT_ROOT; an overlay other than the one inside it is unpacked over it at boot" ;;
  esac
}

prebuilt_root_problems() {
  _sqfs="$1"; _ovl="$2"
  [ -f "$_sqfs" ] || { echo "no $PREBUILT_ROOT_NAME"; return; }
  [ "$(head -c 4 "$_sqfs")" = hsqs ] || { echo "$PREBUILT_ROOT_NAME is not a squashfs"; return; }
  unsquashfs -s "$_sqfs" 2>/dev/null | grep -q 'Compression zstd' || echo "$PREBUILT_ROOT_NAME is not zstd-compressed"
  _listing=$(unsquashfs -l "$_sqfs" 2>/dev/null)
  for _p in sbin/openrc sbin/init bin/busybox usr/sbin/sshd sbin/apk lib/apk/db/installed etc/inittab; do
    echo "$_listing" | grep -qx "squashfs-root/$_p" || echo "$PREBUILT_ROOT_NAME lacks /$_p"
  done
  [ "$(unsquashfs -cat "$_sqfs" usr/share/aloop/root-apkovl.sha256 2>/dev/null)" = "$(sha256sum "$_ovl" | cut -d' ' -f1)" ] \
    || echo "$PREBUILT_ROOT_NAME was built from another overlay than $(basename "$_ovl")"
  unsquashfs -cat "$_sqfs" etc/conf.d/modloop 2>/dev/null | grep -qx 'overlay_size=' || echo "$PREBUILT_ROOT_NAME would overlay the kernel modules and run depmod at every boot"
  _installed=$(unsquashfs -cat "$_sqfs" usr/share/aloop/root-packages 2>/dev/null)
  for _pkg in alpine-base $(tar -xzOf "$_ovl" --wildcards '*etc/apk/world' 2>/dev/null); do
    echo "$_installed" | grep -qx "${_pkg%%[<>=~@]*}" || echo "$PREBUILT_ROOT_NAME lacks the world package $_pkg"
  done
}

check_image_libraries() {
  _unpacked=$(mktemp -d)
  unsquashfs -q -n -f -d "$_unpacked" "$1" > /dev/null 2>&1 || true
  chmod -R u+rwX "$_unpacked"
  tar -xzf "$2" --no-same-owner -C "$_unpacked"
  chmod -R u+rwX "$_unpacked"
  if _libraries=$(python3 -I "$HERE_DIR/check-libraries.py" "$_unpacked" 2>&1); then
    ok "$_libraries"
  else
    while IFS= read -r _p; do bad "$_p"; done <<EOF
$_libraries
EOF
  fi
  rm -rf "$_unpacked"
}

check_prebuilt_root() {
  [ ! -f "$1" ] || check_image_libraries "$1" "$2"
  _problems=$(prebuilt_root_problems "$1" "$2")
  if [ -z "$_problems" ]; then
    ok "$PREBUILT_ROOT_NAME is a zstd squashfs with OpenRC, sshd, apk's database, every world package and $3"
    return 0
  fi
  while IFS= read -r _p; do bad "$_p"; done <<EOF
$_problems
EOF
}

STAGE_TOOLS_PACKAGES="nftables alsa-utils util-linux-misc"
STAGE_TOOLS="usr/sbin/nft usr/bin/amixer usr/bin/chrt"

vendor_elf_closure() {
  _from="$1"; _into="$2"; shift 2
  _todo="$*"
  _seen=" "
  while [ -n "$_todo" ]; do
    set -- $_todo
    _f="$1"; shift
    _todo="$*"
    case "$_seen" in *" $_f "*) continue ;; esac
    _seen="$_seen$_f "
    [ -e "$_from/$_f" ] || { echo "[boot-tree] ERROR: $_f is not in the fetched Alpine root" >&2; return 1; }
    mkdir -p "$_into/$(dirname "$_f")"
    cp -L "$_from/$_f" "$_into/$_f"
    for _need in $(readelf -d "$_from/$_f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
      case "$_need" in libc.musl-*|ld-musl-*) continue ;; esac
      [ -e "$_into/usr/lib/$_need" ] && continue
      [ -e "$_into/lib/$_need" ] && continue
      for _dir in usr/lib lib; do
        if [ -e "$_from/$_dir/$_need" ]; then _todo="$_todo $_dir/$_need"; break; fi
      done
    done
  done
}

boot_tree_stage_tools() {
  _ovl="$1"; _work="$2"
  sh "$ROOT/image/fetch-alpine-tools.sh" "$_work/alpine-tools" $STAGE_TOOLS_PACKAGES
  vendor_elf_closure "$_work/alpine-tools" "$_ovl" $STAGE_TOOLS
  echo "[boot-tree] stage tools from Alpine $ALPINE_BRANCH $ARCH: $STAGE_TOOLS (with their libraries)"
}

boot_tree_fetch() {
  case "$BOARD" in
    opi-prime) boot_tree_fetch_opi "$1" "$2" ;;
    *)         boot_tree_fetch_rpi "$1" "$2" ;;
  esac
}

boot_tree_extract_alpine_rpi() {
  _work="$1"; _boot="$2"
  _tarball="alpine-rpi-${ALPINE_VERSION}-${ARCH}.tar.gz"
  _url="https://dl-cdn.alpinelinux.org/alpine/${ALPINE_BRANCH}/releases/${ARCH}/${_tarball}"
  if [ -n "${ALPINE_TARBALL:-}" ] && [ -f "${ALPINE_TARBALL}" ]; then
    echo "[boot-tree] using provided tarball ${ALPINE_TARBALL}"
    cp "${ALPINE_TARBALL}" "$_work/$_tarball"
  else
    echo "[boot-tree] downloading $_url"
    curl -fsSL "$_url" -o "$_work/$_tarball"
  fi
  mkdir -p "$_boot"
  tar -xzf "$_work/$_tarball" -C "$_boot"
}

boot_tree_fetch_rpi() {
  _work="$1"; _boot="$2"
  boot_tree_extract_alpine_rpi "$_work" "$_boot"
  if [ -n "${RT_BOOT_DIR:-}" ] && [ -f "$RT_BOOT_DIR/boot/vmlinuz-rpi" ]; then
    cp -a "$RT_BOOT_DIR"/. "$_boot"/
    echo "[boot-tree] PREEMPT_RT kernel $(cat "$RT_BOOT_DIR/boot/aloop-rt-kernel.release" 2>/dev/null) replaces the stock kernel, initramfs, modloop and device trees"
  elif [ "${STOCK_KERNEL:-}" = "layout-only" ]; then
    echo "[boot-tree] STOCK_KERNEL=layout-only: the stock Alpine kernel stays, so this tree checks layout and never plays (no PREEMPT_RT)"
  else
    echo "[boot-tree] ERROR: RT_BOOT_DIR has no boot/vmlinuz-rpi. Fetch the pinned PREEMPT_RT boot set with image/fetch-rt-boot.sh pi <dir>, or set STOCK_KERNEL=layout-only for a tree that is never played" >&2
    return 1
  fi
  echo "[boot-tree] extracted boot files:"; ls "$_boot" | head
}

OPI_ARMBIAN_URL="${OPI_ARMBIAN_URL:-https://dl.armbian.com/orangepiprime/Trixie_current_minimal}"
boot_tree_fetch_opi() {
  _work="$1"; _boot="$2"
  _img_xz="$_work/armbian-opi-prime.img.xz"
  _img="$_work/armbian-opi-prime.img"
  if [ -n "${ARMBIAN_IMAGE:-}" ] && [ -f "${ARMBIAN_IMAGE}" ]; then
    echo "[boot-tree] using provided Armbian image ${ARMBIAN_IMAGE}"
    cp "${ARMBIAN_IMAGE}" "$_img_xz"
  else
    echo "[boot-tree] downloading $OPI_ARMBIAN_URL (stable redirect -- resolved asset version moves every Armbian trunk build)"
    curl -fsSL "$OPI_ARMBIAN_URL" -o "$_img_xz"
  fi
  echo "[boot-tree] decompressing Armbian image"
  xz -dk -f "$_img_xz" -c > "$_img"
  echo "[boot-tree] diagnostic: decompressed image size = $(wc -c < "$_img") bytes, xz source size = $(wc -c < "$_img_xz") bytes"
  echo "[boot-tree] diagnostic: MBR signature (should be 55aa) = $(dd if="$_img" bs=1 skip=510 count=2 2>/dev/null | od -An -tx1 | tr -d ' \n')"
  echo "[boot-tree] diagnostic: eGON.BT0 real byte offsets in the decompressed image = $(grep -abo 'eGON.BT0' "$_img" | head -5 | cut -d: -f1 | tr '\n' ',')"

  mkdir -p "$_boot/opi-boot" "$_boot/opi-uboot"

  _part1_start_sector=$(sfdisk -d "$_img" 2>/dev/null | awk '/img[0-9]* :/{print $4}' | head -n1 | tr -d ',')
  if [ -z "$_part1_start_sector" ]; then
    echo "[boot-tree] ERROR: could not read Armbian image's first partition start sector -- cannot locate the raw U-Boot region" >&2
    return 1
  fi
  _uboot_span_sectors=$((_part1_start_sector - 16))
  if [ "$_uboot_span_sectors" -le 0 ]; then
    echo "[boot-tree] ERROR: partition 1 starts at sector $_part1_start_sector, leaving no room after the sector-16 SPL offset for a U-Boot region" >&2
    return 1
  fi
  dd if="$_img" of="$_boot/opi-uboot/u-boot-sunxi-with-spl.bin.raw" bs=512 skip=16 count="$_uboot_span_sectors" status=none
  _real_end_sector=$(cmp -l "$_boot/opi-uboot/u-boot-sunxi-with-spl.bin.raw" /dev/zero 2>/dev/null | tail -n1 | awk '{print int(($1-1)/512)+1}')
  [ -n "$_real_end_sector" ] || _real_end_sector="$_uboot_span_sectors"
  dd if="$_boot/opi-uboot/u-boot-sunxi-with-spl.bin.raw" of="$_boot/opi-uboot/u-boot-sunxi-with-spl.bin" bs=512 count="$_real_end_sector" status=none
  rm -f "$_boot/opi-uboot/u-boot-sunxi-with-spl.bin.raw"
  echo "[boot-tree] extracted real U-Boot blob starting at source sector 16 ($_real_end_sector of $_uboot_span_sectors sectors were non-zero content)"

  _part_offset=$((_part1_start_sector * 512))
  _mnt="$_work/opi-root-mnt"
  mkdir -p "$_mnt"
  if ! command -v losetup >/dev/null 2>&1; then
    echo "[boot-tree] ERROR: losetup unavailable on this host -- Orange Pi Prime boot-tree extraction needs a real Linux loop-mount (works in CI; not on this dev host)" >&2
    return 1
  fi
  _loop=$(sudo losetup --show -fP -o "$_part_offset" "$_img")
  sudo mount -o ro "$_loop" "$_mnt"
  cp "$_mnt"/boot/vmlinuz-* "$_boot/opi-boot/" 2>/dev/null || cp "$_mnt"/boot/Image* "$_boot/opi-boot/" 2>/dev/null || true
  find "$_mnt/boot" -iname 'sun50i-h5-orangepi-prime.dtb' -exec cp {} "$_boot/opi-boot/" \; 2>/dev/null || true
  _kver=$(sudo ls "$_mnt/lib/modules" | head -n1)
  [ -n "$_kver" ] || { echo "[boot-tree] ERROR: no kernel modules directory in the Armbian rootfs" >&2; return 1; }
  mkdir -p "$_work/modloop/lib/modules" "$_work/opi-fw/lib/firmware/rtlwifi"
  sudo tar -C "$_mnt/lib/modules" -cf - "$_kver" | tar -C "$_work/modloop/lib/modules" -xf -
  sudo tar -C "$_mnt/lib/firmware" -chf - rtlwifi/rtl8723bs_nic.bin rtlwifi/rtl8723bs_ap_wowlan.bin rtlwifi/rtl8723bs_wowlan.bin | tar -C "$_work/opi-fw/lib/firmware" -xf -
  for _pair in regulatory.db-upstream:regulatory.db regulatory.db.p7s-upstream:regulatory.db.p7s; do
    _from="${_pair%%:*}"; _to="${_pair#*:}"; _src=""
    for _d in usr/lib/firmware lib/firmware; do
      if sudo test -f "$_mnt/$_d/$_from"; then _src="$_mnt/$_d/$_from"; break; fi
    done
    [ -n "$_src" ] || { echo "[boot-tree] ERROR: $_from not found in the Armbian rootfs" >&2; return 1; }
    sudo cp -L "$_src" "$_work/opi-fw/lib/firmware/$_to"
  done
  sudo chown -R "$(id -u):$(id -g)" "$_work/modloop" "$_work/opi-fw"
  sudo umount "$_mnt"
  sudo losetup -d "$_loop"
  if [ -n "${OPI_RT_KERNEL_DIR:-}" ]; then
    _rtk=$(cat "$OPI_RT_KERNEL_DIR/kernel.release")
    rm -f "$_boot/opi-boot"/vmlinuz-*
    cp "$OPI_RT_KERNEL_DIR/Image" "$_boot/opi-boot/vmlinuz-$_rtk"
    rm -rf "$_work/modloop/lib/modules"
    mkdir -p "$_work/modloop/lib/modules"
    cp -a "$OPI_RT_KERNEL_DIR/root/lib/modules/$_rtk" "$_work/modloop/lib/modules/"
    echo "[boot-tree] using the PREEMPT_RT kernel $_rtk from $OPI_RT_KERNEL_DIR (kernel and modloop; the Armbian dtb stays, the mainline dtb lacks the CPU regulator, operating points and thermal zone)"
  elif [ "${STOCK_KERNEL:-}" = "layout-only" ]; then
    echo "[boot-tree] STOCK_KERNEL=layout-only: Armbian's own kernel stays, so this image checks layout and never plays (no PREEMPT_RT)"
  else
    echo "[boot-tree] ERROR: no OPI_RT_KERNEL_DIR. Fetch the pinned PREEMPT_RT boot set with image/fetch-rt-boot.sh opi <dir>, or set STOCK_KERNEL=layout-only for an image that is never played" >&2
    return 1
  fi

  if [ -z "$(find "$_boot/opi-boot" -iname 'sun50i-h5-orangepi-prime.dtb' 2>/dev/null)" ]; then
    echo "[boot-tree] ERROR: sun50i-h5-orangepi-prime.dtb not found in the extracted Armbian /boot -- Armbian's dtb file naming may have changed, check $_mnt/boot manually" >&2
    return 1
  fi
  ( boot_tree_fetch_alpine_opi "$_work" "$_boot" )
  boot_tree_add_ramoops_opi "$_boot/opi-boot/sun50i-h5-orangepi-prime.dtb" || return 1
  boot_tree_fix_opi_display "$_boot/opi-boot/sun50i-h5-orangepi-prime.dtb" || return 1
  mksquashfs "$_work/modloop/lib" "$_boot/opi-boot/modloop-opi" -comp xz -noappend -quiet
  echo "[boot-tree] extracted Orange Pi Prime boot tree:"; ls "$_boot/opi-boot" "$_boot/opi-uboot"
}

insert_before_root_close() {
  head -n -1 "$1"; cat "$2"; echo "};"
}

boot_tree_add_ramoops_opi() {
  _dtb="$1"
  command -v dtc >/dev/null 2>&1 || { echo "[boot-tree] ERROR: dtc unavailable -- cannot add the ramoops node (install device-tree-compiler)" >&2; return 1; }
  _dts="$_dtb.dts"; _node="$_dtb.ramoops.dtsi"
  cat > "$_node" <<'NODE'
	reserved-memory {
		#address-cells = <1>;
		#size-cells = <1>;
		ranges;

		ramoops@7f000000 {
			compatible = "ramoops";
			reg = <0x7f000000 0x100000>;
			record-size = <0x20000>;
			console-size = <0x80000>;
		};
	};
NODE
  dtc -q -I dtb -O dts -o "$_dts" "$_dtb" || { echo "[boot-tree] ERROR: dtc could not decompile $_dtb" >&2; return 1; }
  [ "$(tail -n 1 "$_dts")" = "};" ] || { echo "[boot-tree] ERROR: unexpected dts layout in $_dtb" >&2; return 1; }
  insert_before_root_close "$_dts" "$_node" > "$_dts.new" || return 1
  dtc -q -I dts -O dtb -o "$_dtb" "$_dts.new" || { echo "[boot-tree] ERROR: dtc could not compile the ramoops dtb" >&2; return 1; }
  rm -f "$_dts" "$_dts.new" "$_node"
  grep -aq ramoops "$_dtb" || { echo "[boot-tree] ERROR: ramoops node missing from $_dtb" >&2; return 1; }
  echo "[boot-tree] dtb: ramoops reserved region at 0x7f000000 (1 MiB) for pstore"
}

boot_tree_fix_opi_display() {
  _dtb="$1"
  command -v fdtget >/dev/null 2>&1 && command -v fdtput >/dev/null 2>&1 || { echo "[boot-tree] ERROR: fdtget/fdtput unavailable -- cannot fix the Orange Pi Prime display pipeline" >&2; return 1; }
  _m0=$(fdtget -t x "$_dtb" /soc/mixer@1100000 phandle) || { echo "[boot-tree] ERROR: mixer0 not found in $_dtb" >&2; return 1; }
  fdtput -t x "$_dtb" /display-engine allwinner,pipelines "$_m0" || return 1
  fdtput -t s "$_dtb" /soc/mixer@1200000 status disabled || return 1
  fdtput -t s "$_dtb" /soc/lcd-controller@1c0d000 status disabled || return 1
  echo "[boot-tree] dtb: display pipeline is mixer0 only (no driver binds mixer1 on this kernel), so DRM and /dev/fb0 come up"
}

boot_tree_fetch_alpine_opi() {
  _aw="$1"; _ab="$2"
  boot_tree_extract_alpine_rpi "$_aw" "$_aw/alpine-rpi" >/dev/null
  mkdir -p "$_ab/opi-boot"
  cp "$_aw/alpine-rpi/boot/initramfs-rpi" "$_ab/opi-boot/initramfs-opi"
  cp -r "$_aw/alpine-rpi/apks" "$_ab/apks"
  cp "$_aw/alpine-rpi/.alpine-release" "$_ab/.alpine-release"
  : > "$_ab/.boot_repository"
  echo "[boot-tree] Alpine $(cat "$_ab/.alpine-release") initramfs and apks repository (kernel: Armbian)"
}

boot_tree_apkovl_opi() {
  _ovl="$1"; _work="$2"
  sed -i -e 's|^instrument_device = hw:0,0|# instrument_device = hw:0,0|' -e 's|^# instrument_device_match = AIR 192|instrument_device_match = AIR 192|' "$_ovl/etc/aloop.conf"
  mkdir -p "$_ovl/etc/network" "$_ovl/etc/ssh" "$_ovl/etc/runlevels/boot"
  printf 'auto lo\niface lo inet loopback\n\nauto eth0\niface eth0 inet dhcp\n' > "$_ovl/etc/network/interfaces"
  mkdir -p "$_ovl/etc/runlevels/default" "$_ovl/etc/network/if-up.d"
  ln -sf /etc/init.d/networking "$_ovl/etc/runlevels/default/networking"
  cat > "$_ovl/etc/network/if-up.d/dad" <<'DAD'
#!/bin/sh
has_flag() {
	ip address show dev $IFACE up | grep -q " $1 "
}
counter=5
while [ "$counter" -gt 0 ] &&
	has_flag tentative &&
	! has_flag dadfailed; do
	sleep 0.2
	counter=$((counter - 1))
done
DAD
  chmod +x "$_ovl/etc/network/if-up.d/dad"
  mkdir -p "$_ovl/etc/modprobe.d"
  printf 'options r8723bs rtw_power_mgnt=0 rtw_ips_mode=0\n' > "$_ovl/etc/modprobe.d/r8723bs.conf"
  cp -a "$_work/opi-fw/." "$_ovl/"
  if [ -n "${OPI_TEST_AUTHORIZED_KEYS:-}" ] && [ -f "$OPI_TEST_AUTHORIZED_KEYS" ]; then
    mkdir -p "$_ovl/root/.ssh" && chmod 700 "$_ovl/root/.ssh"
    cp "$OPI_TEST_AUTHORIZED_KEYS" "$_ovl/root/.ssh/authorized_keys" && chmod 600 "$_ovl/root/.ssh/authorized_keys"
  fi
  mkdir -p "$_ovl/etc"
  echo 'rc_logger="YES"' >> "$_ovl/etc/rc.conf"
  cat > "$_ovl/etc/local.d/05-pstore.start" <<'PSTORE'
#!/bin/sh
mountpoint -q /sys/fs/pstore || mount -t pstore pstore /sys/fs/pstore 2>/dev/null
P=$(/opt/aloop/audio-setup.sh media) || P=/media/mmcblk0p1
if ls /sys/fs/pstore/* >/dev/null 2>&1; then
    mount -o remount,rw "$P" 2>/dev/null
    mkdir -p "$P/pstore"
    for f in /sys/fs/pstore/*; do
        cp "$f" "$P/pstore/$(basename "$f").$(ls "$P/pstore" | wc -l)" 2>/dev/null && rm -f "$f"
    done
    sync
    mount -o remount,ro "$P" 2>/dev/null
fi
PSTORE
  chmod +x "$_ovl/etc/local.d/05-pstore.start"
  sed -i -e 's/^# synth_voices = 8/synth_voices = 2/' -e 's/^# pool_mb = 0/pool_mb = 88/' "$_ovl/etc/aloop.conf"
  sed -i -e 's/SCAN_INTERVAL:-15}/SCAN_INTERVAL:-60}/' -e 's/AP_SCAN_IDLE:-90}/AP_SCAN_IDLE:-300}/' "$_ovl/opt/aloop/autoap.sh"
  sed -i 's/lowlatency=1/lowlatency=0/' "$_ovl/etc/modprobe.d/aloop-usb-audio.conf"
  rm -f "$_ovl/etc/runlevels/boot/syslog"
  cat > "$_ovl/etc/local.d/15-irq-affinity.start" <<'IRQ'
#!/bin/sh
CORE0_ONLY=1
for irq in $(awk -F: '/eth0|sunxi-mmc|ehci|ohci|musb/ {gsub(/ /, "", $1); print $1}' /proc/interrupts); do
  echo "$CORE0_ONLY" > /proc/irq/$irq/smp_affinity 2>/dev/null || true
done
IRQ
  chmod +x "$_ovl/etc/local.d/15-irq-affinity.start"
  echo "[boot-tree] opi-prime overlay: eth0 DHCP, AIR 192 instrument, RTL8723BS firmware and regdb"
}

boot_tree_portal() {
  _ovl="$1"; _build="$2/portal-build"
  mkdir -p "$_ovl/opt/aloop" "$_build/src"
  cp -r "$ROOT/portal" "$ROOT/web" "$_build/"
  cp -r "$ROOT/src/portal" "$ROOT/src/storage" "$_build/src/"
  if [ -n "${PORTAL_BIN:-}" ]; then
    cp "$PORTAL_BIN" "$_ovl/opt/aloop/aloop-portal"
  elif [ "$(uname -m)" = aarch64 ] || [ -n "${PORTAL_CXX:-}" ]; then
    sh "$_build/portal/build.sh" "$_ovl/opt/aloop/aloop-portal" -static -s
  else
    echo "[boot-tree] WARNING: this $(uname -m) host builds no aarch64 portal, set PORTAL_BIN or PORTAL_CXX: the image has no browser portal"
    return 0
  fi
  chmod 755 "$_ovl/opt/aloop/aloop-portal"
  node "$_build/web/build.mjs" "$_ovl/opt/aloop/web" | tail -1
  cat > "$_ovl/etc/init.d/aloop-portal" <<'SVC'
#!/sbin/openrc-run
name="aloop-portal"
description="the browser portal on the Wi-Fi access point"
supervisor=supervise-daemon
command="/opt/aloop/aloop-portal"
command_args="--background yes"
output_log="/var/log/aloop-portal.log"
error_log="/var/log/aloop-portal.log"
respawn_delay=2
respawn_max=10
respawn_period=120
depend() { after aloop autoap; }
SVC
  chmod 755 "$_ovl/etc/init.d/aloop-portal"
  echo "[boot-tree] laid in the browser portal ($(du -h "$_ovl/opt/aloop/aloop-portal" | cut -f1) server)"
}

boot_tree_apkovl() {
  _work="$1"; _boot="$2"
  OVL="$_work/ovl"
  mkdir -p "$OVL/etc/local.d" "$OVL/etc/runlevels/sysinit" "$OVL/etc/runlevels/boot" \
           "$OVL/etc/runlevels/default" "$OVL/etc/runlevels/shutdown" "$OVL/etc/init.d" "$OVL/opt/aloop" "$OVL/effects/user" "$OVL/effects/delayverb"

  cp "$ROOT/kernel/rt-tune.sh"        "$OVL/opt/aloop/rt-tune.sh"
  mkdir -p "$OVL/etc/modprobe.d"
  cp "$ROOT/kernel/snd-usb-audio.conf" "$OVL/etc/modprobe.d/aloop-usb-audio.conf"
  mkdir -p "$OVL/etc/modules-load.d" "$OVL/etc/conf.d"
  echo 'overlay_size=' > "$OVL/etc/conf.d/modloop"
  printf 'i2c-dev\n' > "$OVL/etc/modules-load.d/aloop-display.conf"
  if board_has_bluetooth_midi "$BOARD"; then printf 'hci_uart\ncmac\n' > "$OVL/etc/modules-load.d/aloop-bluetooth.conf"; fi
  if board_supports_usb_gadget "$BOARD"; then
    cp "$ROOT/src/usb/f_uac2-gadget.sh" "$OVL/opt/aloop/usb-gadget.sh"
  fi
  cp "$ROOT/src/usb/usb-automount-setup.sh" "$OVL/etc/local.d/25-usb-automount.start"
  cat > "$OVL/etc/local.d/90-boot-done.start" <<'BOOTDONE'
#!/bin/sh
mkdir -p /run/aloop && : > /run/aloop/boot-done
BOOTDONE
  cp "$ROOT/src/usb/usb-automount.sh" "$OVL/opt/aloop/usb-automount.sh"
  cp "$ROOT/src/net/autoap.sh"        "$OVL/opt/aloop/autoap.sh"
  cp -r "$ROOT/src/net/config"        "$OVL/etc/aloop-net"
  cp "$ROOT/config/aloop.conf"        "$OVL/etc/aloop.conf"
  cp "$ROOT/config/controls.conf"     "$OVL/etc/aloop-controls.conf"
  sed -i 's/^# hardware_watchdog = /hardware_watchdog = /' "$OVL/etc/aloop.conf"
  cp "$ROOT/config/audio-setups.conf" "$OVL/etc/aloop-audio-setups.conf"
  audio_setup_of_build > "$OVL/etc/aloop-audio-setup"
  echo "$BOARD" > "$OVL/etc/aloop-board"
  cp "$ROOT/image/audio-setup.sh" "$OVL/opt/aloop/audio-setup.sh"
  cp "$ROOT/image/net-idle.sh" "$OVL/opt/aloop/net-idle.sh"
  if board_offers_bootloader_update "$BOARD"; then cp "$ROOT/image/bootloader-update.sh" "$OVL/opt/aloop/bootloader-update.sh"; fi
  cp "$ROOT/image/config/stage-firewall.nft" "$OVL/etc/aloop-stage-firewall.nft"
  if [ -d "$ROOT/test/hardware" ]; then
    mkdir -p "$OVL/opt/aloop/test"
    cp -r "$ROOT/test/hardware" "$OVL/opt/aloop/test/hardware"
    chmod +x "$OVL/opt/aloop/test/hardware/"*.sh 2>/dev/null || true
  fi

  mkdir -p "$OVL/usr/lib"
  if [ -d "$ROOT/vendor/lib-aarch64" ]; then
    cp "$ROOT/vendor/lib-aarch64/"*.so* "$OVL/usr/lib/"
    echo "[boot-tree] laid in vendored runtime libs: $(ls "$OVL/usr/lib")"
  else
    echo "[boot-tree] WARNING: no vendor/lib-aarch64 — aloop will fail to start (missing libasound/liblilv)"
  fi

  mkdir -p "$OVL/usr/sbin"
  if [ -d "$ROOT/vendor/sbin-aarch64" ]; then
    cp "$ROOT/vendor/sbin-aarch64/"* "$OVL/usr/sbin/"
    chmod +x "$OVL/usr/sbin/"* 2>/dev/null || true
    echo "[boot-tree] laid in vendored mesh daemons: $(ls "$ROOT/vendor/sbin-aarch64" | tr '\n' ' ')"
  else
    echo "[boot-tree] WARNING: no vendor/sbin-aarch64 — autoap cannot host the ticker AP (missing hostapd/dnsmasq)"
  fi

  if [ -d "$ROOT/vendor/share-alsa" ]; then
    mkdir -p "$OVL/usr/share/alsa"
    cp -r "$ROOT/vendor/share-alsa/"* "$OVL/usr/share/alsa/"
    echo "[boot-tree] laid in vendored ALSA config data (usr/share/alsa/)"
  else
    echo "[boot-tree] WARNING: no vendor/share-alsa — aloop will SEGFAULT opening the default PCM (alsa-lib needs alsa.conf to resolve device names)"
  fi
  boot_tree_stage_tools "$OVL" "$_work"

  if [ -n "${ALOOP_BIN:-}" ] && [ -f "${ALOOP_BIN}" ]; then
    cp "${ALOOP_BIN}" "$OVL/opt/aloop/aloop"; chmod +x "$OVL/opt/aloop/aloop"
    [ ! -f "${ALOOP_BIN}.build" ] || cp "${ALOOP_BIN}.build" "$OVL/opt/aloop/aloop.build"
    echo "[boot-tree] laid in aloop binary ($(du -h "${ALOOP_BIN}" | cut -f1))"
  else
    echo "[boot-tree] WARNING: no ALOOP_BIN — boot tree has no aloop binary"
  fi
  boot_tree_portal "$OVL" "$_work"
  if [ -n "${DELAYVERB_LV2_DIR:-}" ] && [ -d "${DELAYVERB_LV2_DIR}" ]; then
    find "${DELAYVERB_LV2_DIR}" -maxdepth 2 -name 'delayverb.lv2' -exec cp -r {} "$OVL/effects/delayverb/" \;
    echo "[boot-tree] laid in DelayVerb LV2: $(ls "$OVL/effects/delayverb")"
  else
    echo "[boot-tree] WARNING: no DELAYVERB_LV2_DIR — boot tree has no DelayVerb bundle, delay/reverb will be silent no-ops"
  fi

  cp "$ROOT/tools/netboot/etc/init.d/aloop" "$OVL/etc/init.d/aloop"
  mkdir -p "$OVL/usr/local/sbin"
  cp "$ROOT/tools/netboot/etc/restart-guard" "$OVL/usr/local/sbin/reboot"
  chmod 755 "$OVL/usr/local/sbin/reboot"
  cat > "$OVL/etc/init.d/autoap" <<'SVC'
#!/sbin/openrc-run
name="autoap"
description="aloop WiFi: join known net, else host an AP (for Ableton Link)"
supervisor=supervise-daemon
command="/opt/aloop/autoap.sh"
output_log="/var/log/autoap.log"
error_log="/var/log/autoap.log"
respawn_delay=2
respawn_max=10
respawn_period=120
depend() { need localmount; before networking sshd; }
SVC
  cat > "$OVL/etc/init.d/sound-prep" <<'SVC'
#!/sbin/openrc-run
name="sound-prep"
description="what the sound needs before it starts: interrupts, governor and the USB-C sound card"
depend() { need localmount; after modules loopback; before audio-setup aloop; }
start() {
	ebegin "Preparing the sound"
	/opt/aloop/rt-tune.sh >> /var/log/sound-prep.log 2>&1 || true
	[ ! -x /opt/aloop/usb-gadget.sh ] || /opt/aloop/usb-gadget.sh >> /var/log/sound-prep.log 2>&1 || true
	eend 0
}
SVC
  cat > "$OVL/etc/init.d/audio-setup" <<'SVC'
#!/sbin/openrc-run
name="audio-setup"
description="pick the audio setup row, point aloop at its card, set its mixer"
depend() { need localmount; before aloop; }
start() {
	[ ! -x /opt/aloop/aloop-portal ] || /opt/aloop/aloop-portal restore
	ebegin "Choosing the audio setup"
	/opt/aloop/audio-setup.sh prepare >> /var/log/audio-setup.log 2>&1
	eend $?
	/opt/aloop/audio-setup.sh mixer >> /var/log/audio-setup.log 2>&1 &
}
SVC
  cat > "$OVL/etc/init.d/stage-firewall" <<'SVC'
#!/sbin/openrc-run
name="stage-firewall"
description="drop SSH and the UDP control port (reboot, log tail, MIDI verb) on the Wi-Fi interface"
depend() { after aloop; before autoap networking sshd; }
start() {
	if grep -Eq '^[[:space:]]*wifi_control_ports[[:space:]]*=[[:space:]]*open' /etc/aloop.conf; then
		ewarn "wifi_control_ports = open in /etc/aloop.conf: the UDP control port stays reachable over Wi-Fi, SSH does not"
		ebegin "Closing SSH on wlan0"
		sed '/dport 4446/d' /etc/aloop-stage-firewall.nft | nft -f -
		eend $?
		return
	fi
	ebegin "Closing SSH and the UDP control port on wlan0"
	nft -f /etc/aloop-stage-firewall.nft
	eend $?
}
stop() {
	ebegin "Opening SSH and the UDP control port on wlan0"
	nft delete table inet aloop_stage 2>/dev/null
	eend 0
}
SVC
  cat > "$OVL/etc/init.d/net-idle" <<'SVC'
#!/sbin/openrc-run
name="net-idle"
description="power down Ethernet with no cable and Wi-Fi with nobody joined; the wake gesture brings Wi-Fi back"
supervisor=supervise-daemon
command="/opt/aloop/net-idle.sh"
command_args="run"
output_log="/var/log/net-idle.log"
error_log="/var/log/net-idle.log"
respawn_delay=5
respawn_max=5
respawn_period=300
extra_started_commands="wake"
depend() { after aloop autoap; }
wake() {
	ebegin "Waking the radio"
	/opt/aloop/net-idle.sh wake
	eend $?
}
SVC
  chmod +x "$OVL/etc/local.d/"*.start "$OVL/opt/aloop/"*.sh "$OVL/etc/init.d/aloop" "$OVL/etc/init.d/autoap" \
    "$OVL/etc/init.d/sound-prep" "$OVL/etc/init.d/audio-setup" "$OVL/etc/init.d/stage-firewall" "$OVL/etc/init.d/net-idle"

  rl_enable() {
    ln -sf "$1" "$2" 2>/dev/null || : > "$2"
  }
  for _svc in devfs mdev hwdrivers modloop; do
    rl_enable "/etc/init.d/$_svc" "$OVL/etc/runlevels/sysinit/$_svc"
  done
  for _svc in modules hostname syslog; do
    rl_enable "/etc/init.d/$_svc" "$OVL/etc/runlevels/boot/$_svc"
  done
  for _svc in mount-ro killprocs; do
    rl_enable "/etc/init.d/$_svc" "$OVL/etc/runlevels/shutdown/$_svc"
  done
  rl_enable /etc/init.d/local  "$OVL/etc/runlevels/boot/local"
  rl_enable /etc/init.d/loopback "$OVL/etc/runlevels/boot/loopback"
  for _svc in sound-prep audio-setup aloop; do
    rl_enable "/etc/init.d/$_svc" "$OVL/etc/runlevels/boot/$_svc"
  done
  rl_enable /etc/init.d/autoap "$OVL/etc/runlevels/default/autoap"
  rl_enable /etc/init.d/stage-firewall "$OVL/etc/runlevels/default/stage-firewall"
  rl_enable /etc/init.d/net-idle "$OVL/etc/runlevels/default/net-idle"
  [ ! -f "$OVL/etc/init.d/aloop-portal" ] || rl_enable /etc/init.d/aloop-portal "$OVL/etc/runlevels/default/aloop-portal"

  mkdir -p "$OVL/etc/apk"
  for _pkg in openssh-server wpa_supplicant iw; do
    if ! grep -qx "$_pkg" "$OVL/etc/apk/world" 2>/dev/null; then
      echo "$_pkg" >> "$OVL/etc/apk/world"
    fi
  done
  rl_enable /etc/init.d/sshd "$OVL/etc/runlevels/default/sshd"
  mkdir -p "$OVL/etc/ssh/sshd_config.d" "$OVL/etc/conf.d"
  echo 'key_types_to_generate="ed25519"' > "$OVL/etc/conf.d/sshd"
  cat > "$OVL/etc/ssh/sshd_config.d/aloop-debug.conf" <<'SSHCFG'
AddressFamily inet
PermitRootLogin yes
PasswordAuthentication yes
Match LocalAddress 192.168.4.0/24
	DenyUsers *
SSHCFG
  ROOT_HASH=$(sed -n 's/^constexpr const char\* kPublishedRootHash = "\(.*\)";$/\1/p' "$ROOT/src/storage/device_password.h")
  [ -n "$ROOT_HASH" ] || { echo "[boot-tree] ERROR: src/storage/device_password.h names no published root hash" >&2; return 1; }
  mkdir -p "$OVL/etc"
  if [ -f "$OVL/etc/shadow" ]; then
    sed -i "s|^root:[^:]*:|root:${ROOT_HASH}:|" "$OVL/etc/shadow"
  else
    printf 'root:%s:19000:0:::::\n' "$ROOT_HASH" > "$OVL/etc/shadow"
  fi
  chmod 640 "$OVL/etc/shadow"
  echo "[boot-tree] SSH enabled: openssh-server via apk world + sshd service + root password set"

  echo "aloop" > "$OVL/etc/hostname"

  cat > "$OVL/etc/inittab" <<'INITTAB'
::sysinit:/sbin/openrc sysinit
::sysinit:/sbin/openrc boot
::wait:/sbin/openrc default
tty1::respawn:/sbin/getty 38400 tty1
::ctrlaltdel:/sbin/reboot
::shutdown:/sbin/openrc shutdown
INITTAB

  if [ "$BOARD" = "opi-prime" ]; then boot_tree_apkovl_opi "$OVL" "$_work"; fi
  APKOVL="aloop.apkovl.tar.gz"
  APKOVL_TAR="$_work/aloop.apkovl.tar"
  pack_apkovl "$OVL" "$APKOVL_TAR"
  gzip -f "$APKOVL_TAR"
  cp "$_work/$APKOVL" "$_boot/$APKOVL"

  APKOVL_LASTMODE=$(tar -tzvf "$_work/$APKOVL" 2>/dev/null | grep 'opt/aloop/aloop$' | tail -1 | cut -c1-10)
  if [ "$APKOVL_LASTMODE" = "-rwxr-xr-x" ]; then
    echo "[boot-tree] apkovl -> $_boot/$APKOVL ($(du -h "$_work/$APKOVL" | cut -f1)) [aloop binary confirmed +x in archive]"
  elif [ -z "$APKOVL_LASTMODE" ] && [ ! -f "$OVL/opt/aloop/aloop" ]; then
    echo "[boot-tree] apkovl -> $_boot/$APKOVL ($(du -h "$_work/$APKOVL" | cut -f1)) [no ALOOP_BIN this run, nothing to verify]"
  else
    echo "[boot-tree] ERROR: aloop binary is NOT executable in the built apkovl (last entry mode: $APKOVL_LASTMODE) — aloop service will crash-loop with 'Permission denied'"
  fi
  for _x in usr/sbin/hostapd usr/sbin/dnsmasq; do
    _m=$(tar -tzvf "$_work/$APKOVL" 2>/dev/null | grep "$_x\$" | tail -1 | cut -c1-10)
    if [ -z "$_m" ]; then
      echo "[boot-tree] WARNING: $_x missing from the apkovl — the ticker AP cannot start"
    elif [ "$_m" = "-rwxr-xr-x" ]; then
      echo "[boot-tree] $_x confirmed +x in archive"
    else
      echo "[boot-tree] ERROR: $_x is NOT executable in the apkovl (mode: $_m) — autoap will fail to host the ticker AP"
    fi
  done
}

boot_tree_audio_files() {
  _boot="$1"
  _setup="$(audio_setup_of_build)"
  audio_setup_tool suits "$_setup" "$BOARD" || { echo "[boot-tree] ERROR: audio setup '$_setup' is not in config/audio-setups.conf for BOARD=$BOARD" >&2; return 1; }
  audio_setup_tool config-lines "$_setup" > "$_boot/audio.txt"
  echo "$_setup" > "$_boot/audio-setup.txt"
  echo "[boot-tree] audio setup $_setup: audio.txt has $(wc -l < "$_boot/audio.txt") line(s)"
}

boot_tree_config() {
  _boot="$1"
  cp -r "$ROOT/assets/factory-kits" "$_boot/factory-kits"
  if [ "$BOARD" = "opi-prime" ]; then
    boot_tree_config_opi "$_boot"
    return
  fi
  if board_supports_usb_gadget "$BOARD"; then
    cat "$ROOT/image/config/usercfg.txt" >> "$_boot/usercfg.txt"
  else
    grep -v 'dtoverlay=dwc2' "$ROOT/image/config/usercfg.txt" >> "$_boot/usercfg.txt"
    echo "[boot-tree] BOARD=$BOARD has no USB-OTG peripheral controller -- dwc2/f_uac2 gadget overlay omitted"
    if board_needs_dwc2_host "$BOARD"; then
      echo "dtoverlay=dwc2,dr_mode=host" >> "$_boot/usercfg.txt"
      echo "[boot-tree] BOARD=$BOARD USB host runs on the mainline dwc2 driver, not the FIQ dwc_otg driver"
    fi
  fi
  if [ -f "$_boot/config.txt" ] && ! grep -q 'include usercfg.txt' "$_boot/config.txt"; then
    echo "include usercfg.txt" >> "$_boot/config.txt"
  fi
  boot_tree_audio_files "$_boot"
  _existing=""
  [ -f "$_boot/cmdline.txt" ] && _existing="$(tr '\n' ' ' < "$_boot/cmdline.txt")"
  _rt="$(tr '\n' ' ' < "$ROOT/kernel/cmdline.txt")"
  printf '%s\n' "$(printf '%s %s %s' "$_existing" "$_rt" "$PREBUILT_ROOT_ARG" | tr -s ' ' | sed 's/^ //;s/ $//')" \
    > "$_boot/cmdline.txt"
  echo "[boot-tree] boot config merged, cmdline.txt collapsed to a single line (dwc2 + serial + isolcpus)"
  sh "$ROOT/image/patch-initramfs-init.sh" "$_boot/boot/initramfs-rpi"
  [ ! -f "$_boot/boot/initramfs-rpi-2712" ] || sh "$ROOT/image/patch-initramfs-init.sh" "$_boot/boot/initramfs-rpi-2712"
}

boot_tree_config_opi() {
  _boot="$1"
  _rt="$(printf '%s %s' "$(tr '\n' ' ' < "$ROOT/kernel/cmdline.txt")" "$PREBUILT_ROOT_ARG" | tr -s ' ' | sed 's/^ //;s/ $//')"
  _kernel=$(find "$_boot/opi-boot" -iname 'vmlinuz-*' -o -iname 'Image*' 2>/dev/null | head -n1)
  _dtb=$(find "$_boot/opi-boot" -iname 'sun50i-h5-orangepi-prime.dtb' 2>/dev/null | head -n1)
  _initrd=$(find "$_boot/opi-boot" -name 'initramfs-opi' 2>/dev/null | head -n1)
  [ -n "$_kernel" ] || { echo "[boot-tree] ERROR: no kernel image found under $_boot/opi-boot" >&2; return 1; }
  [ -n "$_dtb" ]    || { echo "[boot-tree] ERROR: no sun50i-h5-orangepi-prime.dtb found under $_boot/opi-boot" >&2; return 1; }
  _console="earlycon=uart8250,mmio32,0x01c28000 console=ttyS0,115200"

  boot_tree_write_boot_scr_opi "$_boot" "$(basename "$_kernel")" "$(basename "$_dtb")" "$( [ -n "$_initrd" ] && basename "$_initrd")" "$_rt" "$_console"
  [ -z "$_initrd" ] || sh "$ROOT/image/patch-initramfs-init.sh" "$_initrd"
}

boot_tree_write_boot_scr_opi() {
  _boot="$1"; _kernel_name="$2"; _dtb_name="$3"; _initrd_name="$4"; _rt="$5"; _console="$6"
  if ! command -v mkimage >/dev/null 2>&1; then
    echo "[boot-tree] ERROR: mkimage unavailable -- cannot compile boot.scr (needs u-boot-tools; works in CI, not this dev host)" >&2
    return 1
  fi
  _cmd="$_boot/opi-boot/boot.cmd"
  {
    echo "setenv bootargs \"modules=loop,squashfs,sd-mod,usb-storage panic=10 softlockup_panic=1 hardlockup_panic=1 hung_task_panic=1 printk.time=1 snd-usb-audio.lowlatency=0 $_console $_rt\""
    echo "setenv kernel_addr_r 0x40080000"
    echo "setenv fdt_addr_r 0x4FA00000"
    echo "setenv ramdisk_addr_r 0x4FF00000"
    echo "wdt stop || true"
    echo "load mmc 0:1 \${kernel_addr_r} /boot/$_kernel_name"
    echo "load mmc 0:1 \${fdt_addr_r} /boot/$_dtb_name"
    echo "fdt addr \${fdt_addr_r}"
    echo "fdt resize 65536"
    if [ -n "$_initrd_name" ]; then
      echo "load mmc 0:1 \${ramdisk_addr_r} /boot/$_initrd_name"
      echo "setenv ramdisk_size \${filesize}"
      echo "booti \${kernel_addr_r} \${ramdisk_addr_r}:\${ramdisk_size} \${fdt_addr_r}"
    else
      echo "booti \${kernel_addr_r} - \${fdt_addr_r}"
    fi
  } > "$_cmd"
  mkimage -A arm64 -O linux -T script -C none -a 0 -e 0 -n aloop-boot -d "$_cmd" "$_boot/opi-boot/boot.scr" >/dev/null
  echo "[boot-tree] compiled boot.scr from boot.cmd ($(wc -c < "$_boot/opi-boot/boot.scr") bytes)"
}
