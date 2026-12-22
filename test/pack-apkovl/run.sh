#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
. image/pack-apkovl.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/o/opt/aloop/test/hardware" "$T/o/etc/init.d" "$T/o/etc/local.d" "$T/o/usr/sbin" "$T/o/usr/lib"
for f in opt/aloop/aloop opt/aloop/autoap.sh opt/aloop/test/hardware/run-all.sh etc/init.d/aloop etc/local.d/10-rt-tune.start usr/sbin/hostapd etc/aloop.conf usr/lib/libasound.so.2; do
  echo "$f" > "$T/o/$f"
  chmod 644 "$T/o/$f"
done
ln -s /etc/init.d/aloop "$T/o/etc/link"
pack_apkovl "$T/o" "$T/o.tar"
gzip "$T/o.tar"
FAILED=0
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: expected $3, got $2"; FAILED=1; fi; }
if apkovl_packed_twice "$T/o.tar.gz"; then check "every file once" "$_twice" ""; else echo "PASS every file once"; fi
check "files and links packed" "$(tar -tzf "$T/o.tar.gz" | grep -vc '/$')" 9
check "programs are executable" "$(tar -tzvf "$T/o.tar.gz" | grep -c '^-rwxr-xr-x')" 6
check "data is not" "$(tar -tzvf "$T/o.tar.gz" | grep -c '^-rw-r--r--')" 2
check "everything belongs to root" "$(tar -tzvf "$T/o.tar.gz" --numeric-owner | awk '{ print $2 }' | sort -u)" 0/0
gzip -d "$T/o.tar.gz"
tar -C "$T/o" -rf "$T/o.tar" ./opt/aloop/aloop
gzip "$T/o.tar"
if apkovl_packed_twice "$T/o.tar.gz"; then check "a second copy is found" "$_twice" "./opt/aloop/aloop "; else check "a second copy is found" none found; fi
exit $FAILED
