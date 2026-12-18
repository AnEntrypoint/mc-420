#!/usr/bin/env node
'use strict';
const dgram = require('dgram');
const path = require('path');
const { spawn } = require('child_process');

const PORT = 44462;
const TOKEN = 'witness-token';
const SCRIPT = path.join(__dirname, '..', '..', 'image', 'aloop-midi.js');
const EXPECTED = [`MIDI:${TOKEN}:90 3C 7F`, `MIDI:${TOKEN}:80 3C 00`];

const listener = dgram.createSocket('udp4');
const received = [];
listener.on('message', (msg, from) => {
  received.push(msg.toString());
  listener.send(Buffer.from('OK 3'), from.port, from.address);
});

listener.bind(PORT, '127.0.0.1', () => {
  const child = spawn(process.execPath, [SCRIPT, '--host', '127.0.0.1', '--port', String(PORT), '--token', TOKEN, 'press', '60', '50']);
  let out = '';
  child.stdout.on('data', (d) => { out += d; });
  child.stderr.on('data', (d) => { out += d; });
  child.on('exit', (code) => {
    listener.close();
    const ok = code === 0 && received.length === EXPECTED.length && received.every((m, i) => m === EXPECTED[i]);
    console.log(`${ok ? 'PASS' : 'FAIL'}  press 60 50 ms: datagram sequence ${JSON.stringify(received)}`);
    if (!ok) console.log(out.trim());
    process.exit(ok ? 0 : 1);
  });
});
