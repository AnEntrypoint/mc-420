aloop_root_mode=packages
aloop_root_ro=/media/aloop-root
aloop_root_rw=/media/aloop-rw

aloop_root_source() {
	local opt src=
	for opt in $(cat "$ROOT"/proc/cmdline); do
		case "$opt" in
		aloop_root=*) src="${opt#aloop_root=}" ;;
		esac
	done
	echo "$src"
}

aloop_root_file() {
	local src="$1" found
	if is_url "$src"; then
		$MOCK wget -q -O "$aloop_root_rw/aloop-root.sqfs" "$src" || return 1
		echo "$aloop_root_rw/aloop-root.sqfs"
		return 0
	fi
	for found in "$ROOT"/media/*/"${src#/}"; do
		[ -f "$found" ] && { echo "$found"; return 0; }
	done
	return 1
}

aloop_root_give_up() {
	echo "aloop-root: package install instead: $1"
	$MOCK umount "$aloop_root_ro" 2>/dev/null
	$MOCK umount "$aloop_root_rw" 2>/dev/null
	return 1
}

aloop_everything_comes_from_the_network() {
	local carrier
	is_url "$KOPT_apkovl" && is_url "$(aloop_root_source)" || return 1
	for carrier in "$ROOT"/sys/class/net/eth*/carrier; do
		[ "$(cat "$carrier" 2>/dev/null)" = 1 ] || continue
		echo "aloop-root: the overlay and the root come from the network, no boot medium is searched"
		return 0
	done
	return 1
}

aloop_mount_prebuilt_root() {
	local src file
	src=$(aloop_root_source)
	[ -n "$src" ] || return 1
	mkdir -p "$aloop_root_ro" "$aloop_root_rw"
	$MOCK mount -t tmpfs -o "$rootflags" aloop-rw "$aloop_root_rw" || { aloop_root_give_up "no tmpfs for the writable layer"; return 1; }
	file=$(aloop_root_file "$src") || { aloop_root_give_up "$src could not be read"; return 1; }
	$MOCK modprobe -q overlay 2>/dev/null
	$MOCK mount -t squashfs -o ro,loop "$file" "$aloop_root_ro" || { aloop_root_give_up "$file is not a squashfs this kernel mounts"; return 1; }
	mkdir -p "$aloop_root_rw/upper" "$aloop_root_rw/work"
	$MOCK mount -t overlay -o "lowerdir=$aloop_root_ro,upperdir=$aloop_root_rw/upper,workdir=$aloop_root_rw/work" aloop-root "$sysroot" || { aloop_root_give_up "the overlay mount failed"; return 1; }
	aloop_root_mode=prebuilt
	echo "prebuilt $src" > "$sysroot"/etc/aloop-boot-root
	echo "aloop-root: prebuilt $src mounted read-only with tmpfs on top"
}

aloop_root_is_prebuilt() {
	[ "$aloop_root_mode" = prebuilt ]
}

aloop_keep_root_accounts() {
	local f
	for f in passwd group; do
		[ -f "$aloop_root_ro/etc/$f" ] && [ -f "$1/etc/$f" ] || continue
		awk -F: 'NR == FNR { known[$1] = 1; next } !($1 in known)' "$1/etc/$f" "$aloop_root_ro/etc/$f" > /tmp/aloop-root-accounts
		cat /tmp/aloop-root-accounts >> "$1/etc/$f"
	done
}

aloop_lock_accounts_without_shadow() {
	[ -f "$1/etc/passwd" ] || return 0
	[ -f "$1/etc/shadow" ] || { : > "$1/etc/shadow"; chmod 640 "$1/etc/shadow"; }
	awk -F: 'NR == FNR { known[$1] = 1; next } !($1 in known) { print $1 ":!::0:::::" }' "$1/etc/shadow" "$1/etc/passwd" > /tmp/aloop-locked-accounts
	cat /tmp/aloop-locked-accounts >> "$1/etc/shadow"
}

aloop_unpack_apkovl() {
	local ovl="$1" dest="$2" built
	aloop_root_is_prebuilt || { unpack_apkovl "$ovl" "$dest"; return; }
	built=$(cat "$dest"/usr/share/aloop/root-apkovl.sha256 2>/dev/null)
	if [ -n "$built" ] && [ "$(sha256sum "$ovl" | cut -d' ' -f1)" = "$built" ]; then
		echo "aloop-root: $ovl is already part of the prebuilt root"
		return 0
	fi
	case "$ovl" in
	*.gz)
		if ! gzip -t "$ovl" 2>/dev/null; then
			echo "aloop-root: $ovl is damaged: the settings built into the prebuilt root are used"
			return 0
		fi ;;
	esac
	unpack_apkovl "$ovl" "$dest" || return 1
	aloop_keep_root_accounts "$dest"
	aloop_lock_accounts_without_shadow "$dest"
}

aloop_missing_packages() {
	local p
	for p in $pkgs; do
		grep -qx "P:${p%%[<>=~@]*}" "$sysroot"/lib/apk/db/installed 2>/dev/null || echo "$p"
	done
}

aloop_apk_add() {
	if aloop_root_is_prebuilt && [ -z "$(aloop_missing_packages)" ]; then
		echo "aloop-root: every package of the world is in the prebuilt root"
		return 0
	fi
	apk add "$@"
}
