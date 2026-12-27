#!/usr/bin/env node
const fs = require('fs');

if (process.argv[2] === 'ls') {
  console.log('node.name = "alsa_input.usb-Focusrite_Scarlett_test"\nnode.name = "alsa_input.usb-aloop_aloop_looper_test"');
  process.exit(0);
}
const RATE = 48000;
const TONE_HZ = 440 * 2 ** ((97 - 69) / 12);
const TONE_MS = 120;
const TONE_RELEASE_MS = 2;
const TONE_HEARD_MS = TONE_MS + 30;
const HIT_HZ = 70;
const HIT_MS = 400;
const HIT_FADES_MS = 40;
const LOST_MS = 128;
const start = performance.timeOrigin + performance.now();
let sent = 0;
let loopsGain = 0;
let lost = false;
const said = [];
let bytesHeard = 0;
const hearMore = () => {
  const size = fs.statSync(process.env.BENCH_SOUND).size;
  if (size === bytesHeard) return;
  const fresh = Buffer.alloc(size - bytesHeard);
  const file = fs.openSync(process.env.BENCH_SOUND, 'r');
  fs.readSync(file, fresh, 0, fresh.length, bytesHeard);
  fs.closeSync(file);
  const whole = fresh.lastIndexOf(10) + 1;
  bytesHeard += whole;
  said.push(...fresh.subarray(0, whole).toString().split('\n').filter(Boolean).map((l) => JSON.parse(l)));
};
setInterval(() => {
  const due = Math.floor((performance.timeOrigin + performance.now() - start) * RATE / 1000);
  if (due <= sent) return;
  hearMore();
  if (!lost && said.some((e) => e.lose && e.lose > start && e.lose <= start + due * 1000 / RATE)) {
    lost = true;
    sent += LOST_MS * RATE / 1000;
    return;
  }
  const silentFrom = said.filter((e) => e.off).map((e) => e.off);
  const from = start + sent * 1000 / RATE;
  const tones = said.filter((e) => e.on && e.on < from + 100 && e.on + TONE_HEARD_MS > from && !silentFrom.some((off) => off > e.at && off < e.on)).map((e) => e.on);
  const stopped = said.filter((e) => e.hitsOff).map((e) => e.hitsOff);
  const hits = said.filter((e) => e.hit && !stopped.some((off) => off > e.at && off < e.hit) && e.hit < from + 100 && e.hit + HIT_MS > from);
  const loops = said.filter((e) => e.loops !== undefined).pop();
  const loopsWanted = loops && loops.loops ? 0.05 : 0;
  const chunk = Buffer.alloc((due - sent) * 8);
  for (let i = sent; i < due; i++) {
    const at = start + i * 1000 / RATE;
    const tone = tones.reduce((most, t) => (at < t || at >= t + TONE_HEARD_MS ? most : Math.max(most, Math.exp(-Math.max(0, at - t - TONE_MS) / TONE_RELEASE_MS))), 0);
    loopsGain += (loopsWanted - loopsGain) / 9600;
    const value = Math.round(2 ** 31 * (loopsGain * Math.sin(2 * Math.PI * 300 * i / RATE) + hits.reduce((sum, h) => { const since = at - h.hit; return since < 0 || since > HIT_MS ? sum : sum + 0.3 * h.gain * Math.exp(-since / HIT_FADES_MS) * Math.sin(2 * Math.PI * HIT_HZ * since / 1000); }, 0) + 0.05 * tone * Math.sin(2 * Math.PI * TONE_HZ * i / RATE) + 0.00002 * Math.sin(i * i)));
    chunk.writeInt32LE(value, (i - sent) * 8);
    chunk.writeInt32LE(value, (i - sent) * 8 + 4);
  }
  sent = due;
  fs.writeSync(1, chunk);
}, 3);
