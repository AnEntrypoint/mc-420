#!/usr/bin/env node
const fs = require('fs');

if (process.argv[2] === 'ls') {
  console.log('node.name = "alsa_input.usb-Focusrite_Scarlett_test"');
  process.exit(0);
}
const RATE = 48000;
const TONE_HZ = 440 * 2 ** ((97 - 69) / 12);
const TONE_MS = 120;
const start = performance.timeOrigin + performance.now();
let sent = 0;
let loopsGain = 0;
setInterval(() => {
  const due = Math.floor((performance.timeOrigin + performance.now() - start) * RATE / 1000);
  if (due <= sent) return;
  const said = fs.readFileSync(process.env.BENCH_SOUND, 'utf8').split('\n').filter(Boolean).map((l) => JSON.parse(l));
  const silentFrom = said.filter((e) => e.off).map((e) => e.off);
  const from = start + sent * 1000 / RATE;
  const tones = said.filter((e) => e.on && e.on < from + 100 && e.on + TONE_MS > from && !silentFrom.some((off) => off > e.at && off < e.on)).map((e) => e.on);
  const loops = said.filter((e) => e.loops !== undefined).pop();
  const loopsWanted = loops && loops.loops ? 0.05 : 0;
  const chunk = Buffer.alloc((due - sent) * 8);
  for (let i = sent; i < due; i++) {
    const at = start + i * 1000 / RATE;
    const on = tones.some((t) => at >= t && at < t + TONE_MS);
    loopsGain += (loopsWanted - loopsGain) / 9600;
    const value = Math.round(2 ** 31 * (loopsGain * Math.sin(2 * Math.PI * 300 * i / RATE) + (on ? 0.05 * Math.sin(2 * Math.PI * TONE_HZ * i / RATE) : 0) + 0.00002 * Math.sin(i * i)));
    chunk.writeInt32LE(value, (i - sent) * 8);
    chunk.writeInt32LE(value, (i - sent) * 8 + 4);
  }
  sent = due;
  fs.writeSync(1, chunk);
}, 3);
