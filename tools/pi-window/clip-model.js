const fs = require('fs');
const [captureFile, tapFile] = process.argv.slice(2);
const sr = 48000;
const read = (file, channels) => {
  const b = fs.readFileSync(file), n = Math.floor(b.length / (channels * 4)), v = new Float64Array(n);
  for (let i = 0; i < n; i++) v[i] = b.readInt32LE(i * channels * 4) / 2147483648;
  return v;
};
const onsetOf = (v) => {
  const block = sr / 10, loud = [];
  for (let s = 0; s + block <= v.length; s += block) {
    let e = 0;
    for (let i = s; i < s + block; i++) e += v[i] * v[i];
    loud.push(10 * Math.log10(e / block + 1e-20) > -40);
  }
  return loud.findIndex((on, i) => on && i >= 10 && !loud.slice(i - 10, i).some(Boolean) && loud.slice(i, i + 20).filter(Boolean).length >= 15) * block;
};
const spikes = (v) => {
  const d2 = new Float64Array(v.length);
  for (let i = 2; i < v.length; i++) d2[i] = Math.abs(v[i] - 2 * v[i - 1] + v[i - 2]);
  let sq = 0, last = -1e9, count = 0;
  for (let i = 0; i < v.length; i++) {
    if (i >= 480 && d2[i] > 8 * (Math.sqrt(Math.max(0, sq) / 480) + 1e-9) && d2[i] > 0.02 && i - last > 48) { count++; last = i; }
    sq += d2[i] * d2[i] - (i >= 480 ? d2[i - 480] * d2[i - 480] : 0);
  }
  return count;
};
const capture = read(captureFile, 1), tap = read(tapFile, 4);
const capOn = onsetOf(capture), tapOn = onsetOf(tap);
if (capOn < 0 || tapOn < 0) { console.log(JSON.stringify({ captureFile, error: 'no onset', capOn, tapOn })); process.exit(1); }
const windows = (v, on, offsets) => offsets.map((o) => v.subarray(on + Math.round(o * sr), on + Math.round((o + 7) * sr)));
const rms = (list) => Math.sqrt(list.reduce((a, w) => a + w.reduce((s, x) => s + x * x, 0), 0) / list.reduce((a, w) => a + w.length, 0));
const perMinute = (list) => +(list.reduce((a, w) => a + spikes(w), 0) * 60 / (list.length * 7)).toFixed(1);
const singles = [0.5, 20.5], chords = [10.5, 30.5];
const gain = rms(windows(capture, capOn, singles)) / rms(windows(tap, tapOn, singles));
const scaled = windows(tap, tapOn, chords).map((w) => w.map((x) => x * gain));
const clipped = scaled.map((w) => w.map((x) => Math.max(-1, Math.min(1, x))));
const measured = windows(capture, capOn, chords);
const over = (list) => list.reduce((a, w) => a + w.reduce((s, x) => s + (Math.abs(x) > 0.999 ? 1 : 0), 0), 0);
console.log(JSON.stringify({
  captureFile,
  gainDb: +(20 * Math.log10(gain)).toFixed(2),
  chordSpikesPerMinute: { capture: perMinute(measured), aloopOutput: perMinute(windows(tap, tapOn, chords)), aloopOutputAtCaptureGain: perMinute(scaled), aloopOutputAtCaptureGainClipped: perMinute(clipped) },
  chordPeakAtCaptureGain: +Math.max(...scaled.map((w) => w.reduce((p, x) => Math.max(p, Math.abs(x)), 0))).toFixed(2),
  chordFullScaleSamples: { capture: over(measured), model: over(clipped) },
}));
