#!/usr/bin/env node
'use strict';
const dgram = require('dgram');

function arg(name, envName, def) {
  const i = process.argv.indexOf(name);
  if (i > 0 && process.argv[i + 1]) return process.argv[i + 1];
  if (envName && process.env[envName]) return process.env[envName];
  return def;
}

const HOST = arg('--host', 'PI_HOST', '');
const PORT = parseInt(arg('--port', 'PI_PORT', '4446'), 10);
const TOKEN = arg('--token', 'PI_TOKEN', '');
const VALUE_FLAGS = new Set(['--host', '--port', '--token']);
const args = [];
for (let i = 2; i < process.argv.length; i++) {
  if (VALUE_FLAGS.has(process.argv[i])) { i++; continue; }
  args.push(process.argv[i]);
}

function usage(code) {
  console.error('usage: node image/aloop-midi.js --host <ip> --token <secret> [--port 4446] <command>');
  console.error('  raw <hex byte> [hex byte ...]        send those MIDI bytes, e.g. raw 90 3C 7F');
  console.error('  press <note> [ms=100] [ch=0] [vel=127]  note-on, hold ms, note-off (note/ch/vel decimal)');
  console.error('Host and token may come from PI_HOST / PI_TOKEN instead of flags.');
  process.exit(code);
}

function send(payload) {
  return new Promise((resolve, reject) => {
    const sock = dgram.createSocket('udp4');
    const timer = setTimeout(() => {
      sock.close();
      reject(new Error('no reply: token, host or port wrong, or the listener is off'));
    }, 2000);
    sock.on('message', (msg) => {
      clearTimeout(timer);
      sock.close();
      resolve(msg.toString());
    });
    sock.send(Buffer.from(payload), PORT, HOST, (err) => {
      if (err) { clearTimeout(timer); sock.close(); reject(err); }
    });
  });
}

function hexByte(text) {
  if (!/^[0-9a-fA-F]{1,2}$/.test(text)) usage(2);
  return parseInt(text, 16);
}

const ACTIVE_SENSING = 0xfe;
const SIGN_OF_LIFE_EVERY_MS = 500;

function bytesPayload(bytes) {
  return 'MIDI:' + TOKEN + ':' + bytes.map((b) => b.toString(16).padStart(2, '0').toUpperCase()).join(' ');
}

async function sendBytes(label, bytes) {
  const reply = await send(bytesPayload(bytes));
  console.log(`[aloop-midi] ${label} -> ${reply}`);
  return reply;
}

async function main() {
  if (!HOST || !TOKEN) usage(2);
  const [cmd, ...rest] = args;
  if (cmd === 'raw') {
    if (rest.length === 0) usage(2);
    const bytes = rest.map(hexByte);
    await sendBytes('raw ' + rest.join(' '), bytes);
  } else if (cmd === 'press') {
    const note = parseInt(rest[0], 10);
    const ms = parseInt(rest[1] || '100', 10);
    const ch = parseInt(rest[2] || '0', 10) & 0x0f;
    const vel = parseInt(rest[3] || '127', 10);
    if (!(note >= 0 && note <= 127) || !(vel >= 1 && vel <= 127)) usage(2);
    await sendBytes(`note-on ${note} vel ${vel} ch ${ch}`, [0x90 | ch, note, vel]);
    const signsOfLife = setInterval(() => send(bytesPayload([ACTIVE_SENSING])).catch(() => {}), SIGN_OF_LIFE_EVERY_MS);
    await new Promise((r) => setTimeout(r, ms));
    clearInterval(signsOfLife);
    await sendBytes(`note-off ${note} ch ${ch}`, [0x80 | ch, note, 0]);
  } else {
    usage(2);
  }
}

main().catch((err) => { console.error('[aloop-midi] ' + err.message); process.exit(1); });
