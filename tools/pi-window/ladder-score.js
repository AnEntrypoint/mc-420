const fs = require('fs');
const { execFileSync } = require('child_process');
const [file, scorer, ...windows] = process.argv.slice(2);
const sr = 48000;
const all = fs.readFileSync(file);
const out = windows.map((w) => {
  const [name, from, seconds] = w.split(':');
  const slice = all.subarray(Math.round(from * sr) * 4, Math.round((Number(from) + Number(seconds)) * sr) * 4);
  const path = `${file}.slice`;
  fs.writeFileSync(path, Buffer.concat([Buffer.alloc(Math.round(0.04 * sr) * 4), slice]));
  const r = JSON.parse(execFileSync('node', [scorer, path, '1', '1', String(sr)], { maxBuffer: 1 << 24 })).channels[0];
  fs.unlinkSync(path);
  const edge = (r.firstSpikesS || []).filter((t) => t < 0.042).length;
  const length = slice.length / 4 / sr;
  return { name, rmsDb: r.rmsDb, perMinute: +(((r.spikes || 0) - edge) * 60 / length).toFixed(1) };
});
console.log(JSON.stringify(out));
