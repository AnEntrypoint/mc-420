#!/bin/sh
set -eu
BIN=$1
SUM=$(md5sum "$BIN" | cut -c1-32)
echo 'cat <<"PIB64" | base64 -d | gzip -d > /tmp/aloop.new'
gzip -9 -c "$BIN" | base64
echo 'PIB64'
echo "[ \"\$(md5sum /tmp/aloop.new | cut -c1-32)\" = $SUM ] || { echo BADSUM; exit 1; }"
echo 'rc-service aloop stop >/dev/null 2>&1; cp /tmp/aloop.new /opt/aloop/aloop; chmod 755 /opt/aloop/aloop; rm /tmp/aloop.new; rc-service aloop start >/dev/null 2>&1'
echo 'sleep 8; ifconfig lo 127.0.0.1 netmask 255.0.0.0 up; md5sum /opt/aloop/aloop; rc-service aloop status; grep -h "\[synth\]" /var/log/messages | tail -3'
