#!/usr/bin/env node
const fs = require('fs');

if (process.argv[2] === 'ls') {
  console.log('node.name = "alsa_input.usb-Focusrite_Scarlett_test"');
  process.exit(0);
}
const RATE = 48000;
const TONE_HZ = 440 * 2 ** ((97 - 69) / 12);
const TONE_MS = 120;
const HIT_HZ = 70;
const HIT_MS = 250;
const HIT_FADES_MS = 40;
const LOST_MS = 128;
const start = performance.timeOrigin + performance.now();
let sent = 0;
let loopsGain = 0;
let lost = false;
setInterval(() => {
  const due = Math.floor((performance.timeOrigin + performance.now() - start) * RATE / 1000);
  if (due <= sent) return;
  const said = fs.readFileSync(process.env.BENCH_SOUND, 'utf8').split('\n').filter(Boolean).map((l) => JSON.parse(l));
  if (!lost && said.some((e) => e.lose && e.lose > start && e.lose <= start + due * 1000 / RATE)) {
    lost = true;
    sent += LOST_MS * RATE / 1000;
    return;
  }
  const silentFrom = said.filter((e) => e.off).map((e) => e.off);
  const from = start + sent * 1000 / RATE;
  const tones = said.filter((e) => e.on && e.on < from + 100 && e.on + TONE_MS > from && !silentFrom.some((off) => off > e.at && off < e.on)).map((e) => e.on);
  const hits = said.filter((e) => e.hit && e.hit < from + 100 && e.hit + HIT_MS > from);
  const loops = said.filter((e) => e.loops !== undefined).pop();
  const loopsWanted = loops && loops.loops ? 0.05 : 0;
  const chunk = Buffer.alloc((due - sent) * 8);
  for (let i = sent; i < due; i++) {
    const at = start + i * 1000 / RATE;
    const on = tones.some((t) => at >= t && at < t + TONE_MS);
    loopsGain += (loopsWanted - loopsGain) / 9600;
    const value = Math.round(2 ** 31 * (loopsGain * Math.sin(2 * Math.PI * 300 * i / RATE) + hits.reduce((sum, h) => { const since = at - h.hit; return since < 0 || since > HIT_MS ? sum : sum + 0.3 * h.gain * Math.exp(-since / HIT_FADES_MS) * Math.sin(2 * Math.PI * HIT_HZ * since / 1000); }, 0) + (on ? 0.05 * Math.sin(2 * Math.PI * TONE_HZ * i / RATE) : 0) + 0.00002 * Math.sin(i * i)));
    chunk.writeInt32LE(value, (i - sent) * 8);
    chunk.writeInt32LE(value, (i - sent) * 8 + 4);
  }
  sent = due;
  fs.writeSync(1, chunk);
}, 3);
