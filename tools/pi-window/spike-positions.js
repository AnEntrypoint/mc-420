const fs = require('fs');
const [file, channel = '1', channels = '1', srArg = '48000', period = '64'] = process.argv.slice(2);
const ch = Number(channels), c = Number(channel) - 1, sr = Number(srArg), p = Number(period);
const win = Math.round(0.01 * sr), minGap = Math.round(0.001 * sr);
const buf = fs.readFileSync(file);
const frames = Math.floor(buf.length / (ch * 4));
const v = new Float64Array(frames);
for (let i = 0; i < frames; i++) v[i] = buf.readInt32LE((i * ch + c) * 4) / 2147483648;
const d2 = new Float64Array(frames);
for (let i = 2; i < frames; i++) d2[i] = Math.abs(v[i] - 2 * v[i - 1] + v[i - 2]);
let sumsq = 0;
for (let i = 0; i < win && i < frames; i++) sumsq += d2[i] * d2[i];
const spikes = [];
let last = -1e9;
for (let i = win; i < frames; i++) {
  const local = Math.sqrt(Math.max(0, sumsq) / win) + 1e-9;
  if (d2[i] > 8 * local && d2[i] > 0.02 && i - last > minGap) { spikes.push(i); last = i; }
  sumsq += d2[i] * d2[i] - d2[i - win] * d2[i - win];
}
const concentration = (list, q) => {
  let x = 0, y = 0;
  for (const s of list) { const a = 2 * Math.PI * ((s % q) / q); x += Math.cos(a); y += Math.sin(a); }
  return list.length ? Math.hypot(x, y) / list.length : 0;
};
const perSecond = new Array(Math.ceil(frames / sr)).fill(0);
for (const s of spikes) perSecond[Math.floor(s / sr)]++;
const windows = [];
for (let from = 0; from < frames; from += 2 * sr) {
  const list = spikes.filter((s) => s >= from && s < from + 2 * sr);
  if (list.length < 20) continue;
  let best = { q: p, r: 0 };
  for (let q = p * 0.999; q <= p * 1.001; q += p * 0.000002) {
    const r = concentration(list, q);
    if (r > best.r) best = { q, r };
  }
  windows.push({ at: from / sr, spikes: list.length, period: +best.q.toFixed(4), concentration: +best.r.toFixed(2), chance: +Math.sqrt(Math.PI / (4 * list.length)).toFixed(2) });
}
const gaps = spikes.slice(1).map((s, i) => s - spikes[i]);
const counts = new Map();
for (const g of gaps) counts.set(g, (counts.get(g) || 0) + 1);
console.log(JSON.stringify({ file, spikes: spikes.length, perSecond: perSecond.join(' '), commonGaps: [...counts].sort((a, b) => b[1] - a[1]).slice(0, 8), windows }));
