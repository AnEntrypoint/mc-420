#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
R=$T/root
mkdir -p "$R/lib" "$R/usr/lib/plugin/private" "$R/opt/aloop"
library() { echo "int $1(void) { return 0; }" | cc -x c - -nostdlib -shared -fPIC -Wl,-soname,"lib$1.so.1" -o "$2" -Wl,--no-as-needed -x none $3; }
library deep "$R/usr/lib/libdeep.so.1.0" ""
ln -s /usr/lib/libdeep.so.1.0 "$R/usr/lib/libdeep.so.1"
library near "$R/lib/libnear.so.1" "$R/usr/lib/libdeep.so.1.0"
library beside "$R/usr/lib/plugin/private/libbeside.so.1" ""
library plugin "$R/usr/lib/plugin/plugin.so" "$R/usr/lib/plugin/private/libbeside.so.1 -Wl,-rpath,\$ORIGIN/private"
library loader "$R/lib/ld-image.so.1" ""
echo 'void _start(void) {}' | cc -x c - -nostdlib -pie -fPIE -Wl,--dynamic-linker=/lib/ld-image.so.1 -Wl,--no-as-needed -x none "$R/lib/libnear.so.1" -Wl,--allow-shlib-undefined -Wl,-rpath-link,"$R/usr/lib" -o "$R/opt/aloop/aloop"
fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
libraries() { python3 -I image/check-libraries.py "$R" > "$T/said" 2>&1; }
without() { mv "$R/$1" "$T/away"; code=0; libraries || code=$?; mv "$T/away" "$R/$1"; }
check "a complete image passes" 'libraries && grep -q "find all" "$T/said"'
without lib/libnear.so.1
check "a library the program names is missed" '[ "$code" = 1 ] && grep -q "^/opt/aloop/aloop needs libnear.so.1" "$T/said"'
without usr/lib/libdeep.so.1.0
check "a library only another library names is missed, through its dangling link" '[ "$code" = 1 ] && grep -q "^/lib/libnear.so.1 needs libdeep.so.1" "$T/said"'
without usr/lib/plugin/private/libbeside.so.1
check "a library a plugin finds beside itself is missed" '[ "$code" = 1 ] && grep -q "^/usr/lib/plugin/plugin.so needs libbeside.so.1" "$T/said"'
without lib/ld-image.so.1
check "the loader is missed" '[ "$code" = 1 ] && grep -q "needs the loader /lib/ld-image.so.1" "$T/said"'
exit "$fail"
