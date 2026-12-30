#!/usr/bin/env node

const dgram = require('dgram');
const lock = require('../tools/pi-lane/lock');

function arg(name, envName, def) {
  const i = process.argv.indexOf(name);
  if (i > 0 && process.argv[i + 1]) return process.argv[i + 1];
  if (envName && process.env[envName]) return process.env[envName];
  return def;
}

const HOST = arg('--host', 'PI_HOST', process.env.ALOOP_PI_HOST || '192.168.137.132');
const PORT = parseInt(arg('--port', 'PI_PORT', '4446'));
const TOKEN = arg('--token', 'PI_TOKEN', '');

if (!TOKEN) {
  console.error('No token given. Pass --token <secret> or set PI_TOKEN, matching');
  console.error('the token on the Access page of the device\'s portal. Without it the');
  console.error('device-side listener is disabled and this will do nothing.');
  process.exit(2);
}

const WAIT = process.argv.includes('--wait');
const LOOK_EVERY_MS = 5000;

function send() {
  const held = lock.holderOf(process.env.PI_LOCK_FILE || lock.DEFAULT_LOCK);
  if (held && held.holder !== process.env.PI_LOCK_HOLDER) {
    if (WAIT) { console.log(`[reboot] ${held.holder} plays the MC-420: waiting`); setTimeout(send, LOOK_EVERY_MS); return; }
    console.error(`[reboot] refused: ${held.holder} plays the MC-420. Pass --wait to restart it when it is free.`);
    process.exit(3);
  }
  const sock = dgram.createSocket('udp4');
  sock.send(Buffer.from('REBOOT:' + TOKEN), PORT, HOST, (err) => {
    if (err) { console.error('[reboot] send failed:', err.message); process.exit(1); }
    console.log(`[reboot] REBOOT sent to ${HOST}:${PORT}`);
    sock.close();
  });
}

send();
