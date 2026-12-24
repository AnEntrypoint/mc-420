sound_waits_for_network() {
  if tar -tzf "$1" | grep -qE '^(\./)?etc/runlevels/(sysinit|boot)/networking$'; then
    echo "networking runs before the default runlevel, so aloop waits for DHCP"
    return 0
  fi
  _order=$(for _f in ./etc/init.d/aloop etc/init.d/aloop; do tar -xOzf "$1" "$_f" 2>/dev/null; done | grep '^depend()')
  case "$_order" in
    *"after local"*|*"after *"*) echo "aloop is ordered after local, which is ordered after every service, networking included"; return 0 ;;
  esac
  for _s in networking sshd; do
    case "$_order" in *before*"$_s"*) ;; *) echo "aloop is not ordered before $_s"; return 0 ;; esac
  done
  return 1
}
sound_starts_late() {
  _late=$(tar -tzf "$1")
  for _s in sound-prep audio-setup aloop; do
    echo "$_late" | grep -qE "^(\./)?etc/runlevels/boot/$_s$" || { echo "$_s is not in the boot runlevel, so the sound waits for the USB drive, syslog and every script of local.d"; return 0; }
    echo "$_late" | grep -qE "^(\./)?etc/runlevels/default/$_s$" && { echo "$_s is also in the default runlevel"; return 0; }
  done
  _order=$(for _f in ./etc/init.d/sound-prep etc/init.d/sound-prep; do tar -xOzf "$1" "$_f" 2>/dev/null; done | grep '^depend()')
  case "$_order" in *before*aloop*) ;; *) echo "sound-prep is not ordered before aloop: aloop opens the USB-C sound card once, at its start"; return 0 ;; esac
  return 1
}
