#!/bin/sh

set -eu

BOARD="${BOARD:-pi4}"
OUT="${OUT:-aloop-netboot}"
ALPINE_VERSION="${ALPINE_VERSION:-3.20.3}"
ARCH="${ARCH:-aarch64}"
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

. "$HERE/lib-boot-tree.sh"
. "$HERE/pack-apkovl.sh"

echo "[netboot] aloop Alpine $ALPINE_VERSION $ARCH -> $OUT/ (TFTP netboot root)"

BOOT="$WORK/boot"
boot_tree_fetch  "$WORK" "$BOOT"
boot_tree_apkovl "$WORK" "$BOOT"
boot_tree_config "$BOOT"
sed -i '/^dtparam=eth_max_speed=/d' "$BOOT/usercfg.txt"

NBOVL="$WORK/nbovl"
mkdir -p "$NBOVL"
tar -xzf "$BOOT/aloop.apkovl.tar.gz" -C "$NBOVL"
mkdir -p "$NBOVL/etc/network" "$NBOVL/etc/runlevels/default"
cat > "$NBOVL/etc/network/interfaces" <<'IFACE'
auto lo
iface lo inet loopback

auto eth0
iface eth0 inet dhcp
IFACE
cp "$ROOT/src/storage/fetch-factory-kits.sh" "$NBOVL/opt/aloop/fetch-factory-kits.sh"
chmod +x "$NBOVL/opt/aloop/fetch-factory-kits.sh"
cat > "$NBOVL/etc/init.d/factory-kits" <<'SVC'
#!/sbin/openrc-run
name="factory-kits"
description="fetch the factory drum kits from the netboot server once the sound runs"
depend() { after aloop networking; }
start() {
	ebegin "Fetching the factory kits in the background"
	setsid /opt/aloop/fetch-factory-kits.sh </dev/null >/var/log/factory-kits.log 2>&1 &
	eend 0
}
stop() {
	pkill -f /opt/aloop/fetch-factory-kits.sh
	return 0
}
SVC
chmod +x "$NBOVL/etc/init.d/factory-kits"
ln -sf /etc/init.d/factory-kits "$NBOVL/etc/runlevels/default/factory-kits"
tar -C "$BOOT" --owner=0 --group=0 -cf "$BOOT/factory-kits.tar" factory-kits
rm -rf "$BOOT/factory-kits"
ln -sf /etc/init.d/networking "$NBOVL/etc/runlevels/default/networking" 2>/dev/null \
  || : > "$NBOVL/etc/runlevels/default/networking"
NBOVL_TAR="$WORK/nbovl.tar"
pack_apkovl "$NBOVL" "$NBOVL_TAR"
gzip -f "$NBOVL_TAR"
mv "$NBOVL_TAR.gz" "$BOOT/aloop.apkovl.tar.gz"
boot_tree_root "$BOOT"

NB_LASTMODE=$(tar -tzvf "$BOOT/aloop.apkovl.tar.gz" 2>/dev/null | grep 'opt/aloop/aloop$' | tail -1 | cut -c1-10)
if [ "$NB_LASTMODE" = "-rwxr-xr-x" ]; then
  echo "[netboot] overlay: added eth0 dhcp + networking service [aloop binary confirmed +x after repack]"
elif [ -z "$NB_LASTMODE" ] && [ ! -f "$NBOVL/opt/aloop/aloop" ]; then
  echo "[netboot] overlay: added eth0 dhcp + networking service [no ALOOP_BIN this run, nothing to verify]"
else
  echo "[netboot] ERROR: aloop binary lost its +x bit during the netboot overlay repack (last entry mode: $NB_LASTMODE) — aloop service will crash-loop" >&2
fi
for _x in usr/sbin/hostapd usr/sbin/dnsmasq; do
  _m=$(tar -tzvf "$BOOT/aloop.apkovl.tar.gz" 2>/dev/null | grep "$_x\$" | tail -1 | cut -c1-10)
  if [ -z "$_m" ]; then
    echo "[netboot] ERROR: $_x missing from the apkovl — the ticker AP cannot start" >&2
  elif [ "$_m" = "-rwxr-xr-x" ]; then
    echo "[netboot] $_x confirmed +x in archive"
  else
    echo "[netboot] ERROR: $_x is NOT executable in the apkovl (mode: $_m) — autoap will fail to host the AP" >&2
  fi
done

NETBOOT_SERVER="${NETBOOT_SERVER:-192.168.137.1}"
NETBOOT_CLIENT_IP="${NETBOOT_CLIENT_IP:-$(printf '%s' "$NETBOOT_SERVER" | sed 's/\.[0-9][0-9]*$/.100/')}"
MODLOOP_NAME=modloop-rpi
[ "$BOARD" = pi5 ] && MODLOOP_NAME=modloop-rpi-2712
NBCMD="$(sed -e "s/@NETBOOT_SERVER@/$NETBOOT_SERVER/g" -e "s/@NETBOOT_CLIENT_IP@/$NETBOOT_CLIENT_IP/g" -e "s#/boot/modloop-rpi #/boot/$MODLOOP_NAME #" "$ROOT/image/config/netboot-cmdline.txt" | tr '\n' ' ')"
[ "${PREBUILT_ROOT:-build}" != none ] || NBCMD="$(printf '%s' "$NBCMD" | sed 's/ *aloop_root=[^ ]*//')"
if [ -f "$BOOT/cmdline.txt" ] && ! grep -q 'ip=' "$BOOT/cmdline.txt"; then
  _base="$(tr '\n' ' ' < "$BOOT/cmdline.txt" | sed 's/aloop_root=[^ ]*//')"
  printf '%s\n' "$(printf '%s %s' "$_base" "$NBCMD" | tr -s ' ' | sed 's/^ //;s/ $//')" \
    > "$BOOT/cmdline.txt"
  echo "[netboot] appended netboot cmdline as a single line (server=$NETBOOT_SERVER client=$NETBOOT_CLIENT_IP): $NBCMD"
fi

if [ "${NETBOOT_DEBUG:-0}" = "1" ] && [ -f "$BOOT/cmdline.txt" ]; then
  _dbg="$(tr '\n' ' ' < "$BOOT/cmdline.txt" | sed 's/\bquiet\b//g')"
  case " $_dbg " in *" debug_init "*) : ;; *) _dbg="$_dbg debug_init" ;; esac
  printf '%s\n' "$(printf '%s' "$_dbg" | tr -s ' ' | sed 's/^ //;s/ $//')" > "$BOOT/cmdline.txt"
  echo "[netboot] NETBOOT_DEBUG=1: dropped 'quiet', added 'debug_init' (verbose serial init)"
fi

[ -f "$BOOT/boot/modloop-rpi" ]        || { echo "[netboot] ERROR: modloop-rpi missing from boot tree" >&2; exit 1; }
[ -f "$BOOT/boot/initramfs-rpi" ]      || { echo "[netboot] ERROR: initramfs-rpi missing" >&2;            exit 1; }
[ -f "$BOOT/aloop.apkovl.tar.gz" ]     || { echo "[netboot] ERROR: apkovl missing from boot tree" >&2;    exit 1; }
[ -f "$BOOT/$PREBUILT_ROOT_NAME" ] || [ "${PREBUILT_ROOT:-build}" = none ] || { echo "[netboot] ERROR: $PREBUILT_ROOT_NAME missing from boot tree" >&2; exit 1; }
for _f in $(board_firmware_names "$BOARD"); do
  [ -f "$BOOT/$_f" ] || { echo "[netboot] ERROR: $_f (BOARD=$BOARD boot file) missing" >&2; exit 1; }
done

OUT_NEW="${OUT}.new.$$"
OUT_OLD="${OUT}.old.$$"
rm -rf "$OUT_NEW" "$OUT_OLD"
mkdir -p "$OUT_NEW"
cp -a "$BOOT/." "$OUT_NEW/"

chmod -R a+rX "$OUT_NEW"

if [ -d "$OUT" ]; then mv "$OUT" "$OUT_OLD"; fi
mv "$OUT_NEW" "$OUT"
rm -rf "$OUT_OLD"

echo "[netboot] wrote netboot root -> $OUT/ ($(du -sh "$OUT" | cut -f1)) [atomic swap]"
echo "[netboot] serve it: see docs/NETBOOT.md (image/serve-netboot.sh — DHCP+TFTP+HTTP)"
