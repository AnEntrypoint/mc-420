const fs = require('fs');
const [captureFile, tapFile, outFile, targetDb] = process.argv.slice(2);
const blocks = (file, channels) => {
  const b = fs.readFileSync(file), n = Math.floor(b.length / (channels * 4)), out = [];
  for (let s = 0; s + 4800 <= n; s += 4800) {
    let e = 0;
    for (let i = s; i < s + 4800; i++) { const x = b.readInt32LE(i * channels * 4) / 2147483648; e += x * x; }
    out.push(Math.sqrt(e / 4800));
  }
  return out.sort((a, c) => a - c);
};
const p80 = (v) => v[Math.floor(v.length * 0.8)];
const measured = p80(blocks(captureFile, 1)) / p80(blocks(tapFile, 4));
const factor = Math.pow(10, Number(targetDb) / 20) / measured;
const raw = fs.readFileSync(captureFile), out = Buffer.alloc(raw.length);
let over = 0, rawPeak = 0, rawOver = 0;
for (let i = 0; i < raw.length; i += 4) {
  const x = raw.readInt32LE(i) / 2147483648;
  rawPeak = Math.max(rawPeak, Math.abs(x));
  if (Math.abs(x) > 0.999) rawOver++;
  const y = x * factor;
  if (Math.abs(y) > 0.999) over++;
  out.writeInt32LE(Math.round(Math.max(-1, Math.min(0.9999999, y)) * 2147483648), i);
}
fs.writeFileSync(outFile, out);
console.log(JSON.stringify({ capture: captureFile.replace(/.*\//, ''), captureOverTapDb: +(20 * Math.log10(measured)).toFixed(2), rescaleDb: +(20 * Math.log10(factor)).toFixed(2), rawPeak: +rawPeak.toFixed(4), rawFullScaleSamples: rawOver, rescaledSamplesOverFullScale: over }));
