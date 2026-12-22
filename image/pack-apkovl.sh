apkovl_programs() {
  ( cd "$1" && find ./opt/aloop ./etc/local.d ./etc/init.d ./usr/sbin -type f 2>/dev/null \
      \( -path './opt/aloop/aloop' -o -name '*.sh' -o -name '*.start' -o -path './etc/init.d/*' -o -path './usr/sbin/*' \) | sort )
}

pack_apkovl() {
  _list=$(mktemp)
  apkovl_programs "$1" > "$_list"
  tar -C "$1" --owner=0 --group=0 --numeric-owner --anchored --no-wildcards --exclude-from="$_list" -cf "$2" .
  tar -C "$1" --owner=0 --group=0 --numeric-owner --mode='+x' -rf "$2" -T "$_list"
  rm -f "$_list"
}

apkovl_packed_twice() {
  _twice=$(tar -tzf "$1" | grep -v '/$' | sort | uniq -d | tr '\n' ' ')
  [ -n "$_twice" ]
}
