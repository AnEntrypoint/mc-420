const fs = require('fs');
const { execFileSync } = require('child_process');
const [file, scorer, playSeconds = '40'] = process.argv.slice(2);
const sr = 48000;
const all = fs.readFileSync(file);
const total = Math.floor(all.length / 4);
const block = sr / 10;
const loud = [];
for (let s = 0; s + block <= total; s += block) {
  let e = 0;
  for (let i = s; i < s + block; i++) { const v = all.readInt32LE(i * 4) / 2147483648; e += v * v; }
  loud.push(10 * Math.log10(e / block + 1e-20) > -40);
}
const first = loud.findIndex((v, i) => v && i >= 10 && !loud.slice(i - 10, i).some(Boolean) && loud.slice(i, i + 20).filter(Boolean).length >= 15);
if (first < 0) { console.log(JSON.stringify({ file, error: 'no note onset found' })); process.exit(1); }
const onset = first * block;
const measure = (from, seconds) => {
  const slice = all.subarray(from * 4, Math.min(total, from + Math.round(seconds * sr)) * 4);
  const path = `${file}.slice`;
  const lead = Buffer.alloc(Math.round(0.04 * sr) * 4);
  fs.writeFileSync(path, Buffer.concat([lead, slice]));
  const r = JSON.parse(execFileSync('node', [scorer, path, '1', '1', String(sr)], { maxBuffer: 1 << 24 })).channels[0];
  fs.unlinkSync(path);
  const edge = (r.firstSpikesS || []).filter((t) => t < 0.042).length;
  let full = 0;
  for (let i = 0; i < slice.length / 4; i++) if (Math.abs(slice.readInt32LE(i * 4) / 2147483648) > 0.999) full++;
  const length = slice.length / 4 / sr;
  return { seconds: length, rmsDb: r.rmsDb, spikes: (r.spikes || 0) - edge, secondsWithSpikes: r.secondsWithSpikes, fullScale: full };
};
const whole = measure(onset, Number(playSeconds));
const single = [], chord = [];
for (let c = 0; c * 20 < Number(playSeconds); c++) {
  single.push(measure(onset + (c * 20 + 0.5) * sr, 7));
  chord.push(measure(onset + (c * 20 + 10.5) * sr, 7));
}
const sum = (list) => {
  const spikes = list.reduce((a, x) => a + x.spikes, 0), seconds = list.reduce((a, x) => a + x.seconds, 0);
  return { seconds, spikes, perMinute: +(spikes * 60 / seconds).toFixed(1), fullScale: list.reduce((a, x) => a + x.fullScale, 0) };
};
console.log(JSON.stringify({ file, onsetS: onset / sr, whole: { ...whole, perMinute: +(whole.spikes * 60 / whole.seconds).toFixed(1) }, singleNoteSteady: sum(single), chordSteady: sum(chord) }));
