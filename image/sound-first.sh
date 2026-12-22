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
