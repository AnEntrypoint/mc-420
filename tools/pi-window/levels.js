const fs = require('fs');
const [file, from = '0', length] = process.argv.slice(2);
const all = fs.readFileSync(file);
const sr = 48000;
const start = Math.floor(Number(from) * sr);
const end = Math.min(Math.floor(all.length / 4), length ? start + Math.floor(Number(length) * sr) : Infinity);
let peak = 0, energy = 0, full = 0, active = 0;
const seconds = [];
for (let s = start; s < end; s += sr) {
  let p = 0, e = 0;
  const stop = Math.min(end, s + sr);
  for (let i = s; i < stop; i++) {
    const v = Math.abs(all.readInt32LE(i * 4) / 2147483648);
    if (v > p) p = v;
    e += v * v;
    if (v > 0.001) active++;
    if (v > 0.999) full++;
  }
  peak = Math.max(peak, p);
  energy += e;
  seconds.push(`${((s - start) / sr).toFixed(0)}:${(10 * Math.log10(e / (stop - s) + 1e-20)).toFixed(0)}/${p.toFixed(2)}`);
}
console.log(JSON.stringify({ seconds: (end - start) / sr, peak, rmsDb: +(10 * Math.log10(energy / (end - start) + 1e-20)).toFixed(1), fullScale: full, active }));
if (process.env.PER_SECOND) console.log(seconds.join(' '));
