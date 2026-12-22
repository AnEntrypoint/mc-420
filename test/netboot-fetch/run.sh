#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
REPO=$PWD
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
TOKEN=ghs_fakeTokenForTheNetbootFetchWitness0123
mkdir -p "$T/bin" "$T/root/aloop-netboot-pi5/boot" "$T/ovl/usr/sbin" "$T/ovl/usr/bin" "$T/ovl/etc/local.d" "$T/ovl/etc/runlevels/sysinit" "$T/ovl/etc/runlevels/default" "$T/ovl/etc/init.d" "$T/ovl/etc/aloop-net" "$T/ovl/opt/aloop" "$T/ovl/effects/home" "$T/ovl/effects/user"
R5="$T/root/aloop-netboot-pi5"
touch "$R5/bcm2712-rpi-5-b.dtb" "$R5/kernel_2712.img" "$R5/boot/vmlinuz-rpi" "$R5/boot/modloop-rpi" "$R5/boot/modloop-rpi-2712"
tar -C assets -cf "$R5/factory-kits.tar" factory-kits
gzip -c image/config/init-self-recovery.sh > "$R5/boot/initramfs-rpi"
gzip -c image/config/init-self-recovery.sh > "$R5/boot/initramfs-rpi-2712"
printf 'include usercfg.txt\n' > "$R5/config.txt"
printf 'enable_uart=1\ninclude audio.txt\n' > "$R5/usercfg.txt"
TABLE=config/audio-setups.conf sh image/audio-setup.sh config-lines usb > "$R5/audio.txt"
printf 'isolcpus=domain,managed_irq,1,3 ip=192.168.137.100:::255.255.255.0:aloop:eth0:off modloop=http://192.168.137.1/boot/modloop-rpi-2712 panic=10 oops=panic\n' > "$R5/cmdline.txt"
printf 'depend() { need localmount; before autoap networking sshd; }\n' > "$T/ovl/etc/init.d/aloop"
( cd "$T/ovl" && touch etc/local.d/10-rt-tune.start etc/runlevels/sysinit/modloop etc/runlevels/sysinit/hwdrivers etc/init.d/aloop etc/init.d/autoap etc/aloop.conf etc/aloop-net/dnsmasq.conf opt/aloop/autoap.sh etc/runlevels/default/aloop etc/init.d/audio-setup etc/init.d/stage-firewall etc/init.d/net-idle etc/aloop-audio-setups.conf etc/aloop-audio-setup usr/sbin/nft usr/bin/amixer && tar -czf "$R5/aloop.apkovl.tar.gz" . )
( cd "$T/root" && tar -czf aloop-netboot-pi5.tar.gz aloop-netboot-pi5 && python3 -c "import zipfile; z = zipfile.ZipFile('$T/art.zip', 'w'); z.write('aloop-netboot-pi5.tar.gz'); z.close()" )
cat > "$T/bin/gh" <<EOF
#!/bin/sh
case "\$1 \$2" in
  "auth token") echo "$TOKEN" ;;
  api*) echo "https://api.github.com/repos/o/r/actions/artifacts/1/zip" ;;
esac
EOF
cat > "$T/bin/curl" <<EOF
#!/bin/sh
printf '%s\n' "\$@" > "$T/curl.argv"
while [ \$# -gt 0 ]; do
  case "\$1" in
    -o) out="\$2"; shift ;;
    -H) hdr="\$2"; shift ;;
  esac
  shift
done
f="\${hdr#@}"
stat -c %a "\$f" > "$T/hdr.mode"
grep -q "Bearer $TOKEN" "\$f" && : > "$T/hdr.used"
cp "$T/art.zip" "\$out"
EOF
chmod +x "$T/bin/gh" "$T/bin/curl"
out=$(PATH="$T/bin:$PATH" sh tools/netboot/fetch-ci-root.sh pi5 "$T/out" 2>&1)
fail=0
check() { if eval "$2"; then echo "netboot-fetch: $1: yes"; else echo "netboot-fetch: $1: NO"; fail=1; fi; }
check "the token is not on curl's command line" '! grep -q "$TOKEN" "$T/curl.argv"'
check "curl read the token from a header file" '[ -f "$T/hdr.used" ]'
check "the header file was mode 600" '[ "$(cat "$T/hdr.mode")" = 600 ]'
check "the header file is gone afterwards" '[ ! -e "$T/out/.auth-header" ]'
check "the root unpacked and validated (FETCH_DONE 0)" 'echo "$out" | grep -q "FETCH_DONE 0"'
[ "$fail" -eq 0 ] && echo "netboot-fetch: PASS" || { echo "$out" | tail -5; echo "netboot-fetch: FAIL"; }
exit "$fail"
