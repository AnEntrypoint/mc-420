const fs = require('fs');
const [file, channels = '1', channel = '0', from = '8', seconds = '36', expected = ''] = process.argv.slice(2);
const sr = 48000, bins = 100;
const b = fs.readFileSync(file), n = Math.floor(b.length / (Number(channels) * 4));
const all = new Float64Array(n);
for (let i = 0; i < n; i++) all[i] = b.readInt32LE((i * Number(channels) + Number(channel)) * 4) / 2147483648;
const v = all.subarray(Number(from) * sr, Math.min(n, (Number(from) + Number(seconds)) * sr));
const corr = (lag, step) => {
  let ab = 0, aa = 0, bb = 0;
  for (let i = 0; i < sr * 2 && i + lag < v.length; i += step) { ab += v[i] * v[i + lag]; aa += v[i] * v[i]; bb += v[i + lag] * v[i + lag]; }
  return ab / (Math.sqrt(aa * bb) + 1e-20);
};
const lo = expected ? Number(expected) - 400 : sr * 1.5, hi = expected ? Number(expected) + 400 : sr * 4.5;
const coarse = [];
for (let lag = lo; lag <= hi; lag += 4) coarse.push([lag, corr(lag, 7)]);
const top = Math.max(...coarse.map((c) => c[1]));
const near = coarse.find((c) => c[1] > top - 0.005)[0];
let period = near, best = -2;
for (let lag = near - 200; lag <= near + 200; lag++) { const c = corr(lag, 1); if (c > best) { best = c; period = lag; } }
const d2 = new Float64Array(v.length);
for (let i = 2; i < v.length; i++) d2[i] = Math.abs(v[i] - 2 * v[i - 1] + v[i - 2]);
const spikes = [];
let sq = 0, last = -1e9;
for (let i = 0; i < v.length; i++) {
  if (i >= 480 && d2[i] > 8 * (Math.sqrt(Math.max(0, sq) / 480) + 1e-9) && d2[i] > 0.02 && i - last > 48) { spikes.push(i); last = i; }
  sq += d2[i] * d2[i] - (i >= 480 ? d2[i - 480] * d2[i - 480] : 0);
}
const histogram = new Array(bins).fill(0);
for (const s of spikes) histogram[Math.floor(((s % period) / period) * bins)]++;
const periods = +(v.length / period).toFixed(1);
const ranked = histogram.map((count, bin) => ({ phaseS: +((bin * period) / bins / sr).toFixed(3), count })).sort((x, y) => y.count - x.count).slice(0, 4);
let energy = 0;
for (const x of v) energy += x * x;
console.log(JSON.stringify({ file: file.split('/').pop(), channel: Number(channel), rmsDb: +(10 * Math.log10(energy / v.length + 1e-20)).toFixed(1), periodSamples: period, correlation: +best.toFixed(4), periods, spikes: spikes.length, binsWithSpikes: histogram.filter(Boolean).length, topPhaseBins: ranked }));
