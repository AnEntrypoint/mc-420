const fs = require('fs');
const [captureFile, tapFile, marksFile, seconds = '40'] = process.argv.slice(2);
const sr = 48000, taps = 128, fitSpan = 1600, microframe = 6;
const read = (file, channels) => {
  const b = fs.readFileSync(file), n = Math.floor(b.length / (channels * 4)), v = new Float64Array(n);
  for (let i = 0; i < n; i++) v[i] = b.readInt32LE(i * channels * 4) / 2147483648;
  return v;
};
const spikesOf = (v) => {
  const d2 = new Float64Array(v.length);
  for (let i = 2; i < v.length; i++) d2[i] = Math.abs(v[i] - 2 * v[i - 1] + v[i - 2]);
  const out = [];
  let sq = 0, last = -1e9;
  for (let i = 0; i < v.length; i++) {
    if (i >= 480 && d2[i] > 8 * (Math.sqrt(Math.max(0, sq) / 480) + 1e-9) && d2[i] > 0.02 && i - last > 48) { out.push(i); last = i; }
    sq += d2[i] * d2[i] - (i >= 480 ? d2[i - 480] * d2[i - 480] : 0);
  }
  return out;
};
const onsets = (v) => {
  const out = [];
  let quiet = 0;
  for (let s = 0; s + 48 <= v.length; s += 48) {
    let p = 0;
    for (let i = s; i < s + 48; i++) p = Math.max(p, Math.abs(v[i]));
    if (p > 0.02) { if (quiet >= 700) out.push(s); quiet = 0; } else quiet++;
  }
  return out;
};
const capture = read(captureFile, 1), tap = read(tapFile, 4);
const capOn = onsets(capture), tapOn = onsets(tap);
let pairs = [];
for (let shift = -tapOn.length; shift <= tapOn.length; shift++) {
  const list = capOn.map((c, i) => (tapOn[i + shift] === undefined ? null : [c, tapOn[i + shift] - c])).filter(Boolean);
  const offs = list.map((x) => x[1]);
  if (list.length >= 3 && list.length > pairs.length && Math.max(...offs) - Math.min(...offs) < sr / 5) pairs = list;
}
if (!pairs.length) { console.log(JSON.stringify({ captureFile, error: 'note onsets do not align', capOn, tapOn })); process.exit(1); }
const offsetAt = (t) => {
  if (t <= pairs[0][0]) return pairs[0][1];
  for (let i = 1; i < pairs.length; i++)
    if (t <= pairs[i][0]) return pairs[i - 1][1] + ((pairs[i][1] - pairs[i - 1][1]) * (t - pairs[i - 1][0])) / (pairs[i][0] - pairs[i - 1][0]);
  return pairs[pairs.length - 1][1];
};
const marksText = fs.readFileSync(marksFile, 'utf8');
const marks = (marksText.includes('== marks\n') ? marksText.split('== marks\n')[1].split('== data')[0] : marksText).trim().split('\n').slice(1).map((l) => l.split(' ')).map(([kind, f]) => ({ kind, at: Number(f) })).filter((m) => Number.isFinite(m.at));
const second = (v, i) => v[i] - 2 * v[i - 1] + v[i - 2];
const solve = (m, r) => {
  for (let i = 0; i < r.length; i++)
    for (let j = 0; j <= i; j++) {
      let x = m[i][j];
      for (let k = 0; k < j; k++) x -= m[i][k] * m[j][k];
      m[i][j] = i === j ? Math.sqrt(Math.max(x, 1e-18)) : x / m[j][j];
    }
  for (let i = 0; i < r.length; i++) { for (let k = 0; k < i; k++) r[i] -= m[i][k] * r[k]; r[i] /= m[i][i]; }
  for (let i = r.length - 1; i >= 0; i--) { for (let k = i + 1; k < r.length; k++) r[i] -= m[k][i] * r[k]; r[i] /= m[i][i]; }
  return r;
};
const examine = (s) => {
  const guess = Math.round(s + offsetAt(s));
  if (s < fitSpan + 700 || s + 700 >= capture.length || guess < fitSpan + 1700 || guess + 2400 >= tap.length) return null;
  let lag = 0, best = -1;
  for (let l = -1500; l <= 1500; l++) {
    let g = 0, h = 0;
    for (let k = -960; k < -12; k++) { const q = second(tap, guess + l + k); g += second(capture, s + k) * q; h += q * q; }
    const score = g > 0 ? (g * g) / (h + 1e-18) : 0;
    if (score > best) { best = score; lag = l; }
  }
  const t = guess + lag;
  const m = Array.from({ length: taps }, () => new Array(taps).fill(0)), r = new Array(taps).fill(0);
  for (let k = -fitSpan; k < -12; k++)
    for (let i = 0; i < taps; i++) { const x = tap[t + k - i + taps / 2]; r[i] += x * capture[s + k]; for (let j = 0; j <= i; j++) m[i][j] += x * tap[t + k - j + taps / 2]; }
  for (let i = 0; i < taps; i++) m[i][i] += 1e-7;
  const h = solve(m, r);
  const residual = (k, d) => { let p = 0; for (let i = 0; i < taps; i++) p += h[i] * tap[t + k + d - i + taps / 2]; return capture[s + k] - p; };
  const rms = (from, to, d) => { let e = 0; for (let k = from; k < to; k++) e += residual(k, d) ** 2; return Math.sqrt(e / (to - from)); };
  const before = rms(-300, -12, 0);
  let peak = 0;
  for (let k = -4; k <= 12; k++) peak = Math.max(peak, Math.abs(residual(k, 0)));
  if (peak <= 0.02) return { class: 'inAloopOutput', before };
  if (before > 0.008) return { class: 'insideDisturbedAudio', before };
  const fits = [];
  for (let d = -420; d <= 420; d++) fits.push([d, rms(40, 328, d)]);
  const lowest = Math.min(...fits.map((f) => f[1]));
  if (lowest > 0.008) return { class: 'noShiftExplainsIt', before };
  const shift = fits.filter((f) => f[1] < Math.max(1.3 * lowest, 0.003)).sort((a, b) => Math.abs(a[0]) - Math.abs(b[0]))[0][0];
  return { class: shift === 0 ? 'singleGlitch' : 'timeShiftAfterAloop', before, shift };
};
const from = capOn[0], to = from + Number(seconds) * sr;
const xruns = marks.filter((m) => m.kind.endsWith('xrun')).map((m) => m.at);
const digital = spikesOf(tap);
const near = (list, t) => list.some((x) => Math.abs(x - t) <= 0.015 * sr);
const spikes = spikesOf(capture).filter((s) => s >= from && s < to);
const limit = 600, step = Math.max(1, Math.ceil(spikes.length / limit));
const classes = {}, shifts = {};
for (let i = 0; i < spikes.length; i += step) {
  const s = spikes[i], found = examine(s);
  if (!found) continue;
  const t = s + offsetAt(s);
  const key = `${found.class}${near(xruns, t) ? '+xrunMarkNear' : ''}${near(digital, t) ? '+digitalSpikeNear' : ''}`;
  classes[key] = (classes[key] || 0) + 1;
  if (found.shift !== undefined) shifts[found.shift] = (shifts[found.shift] || 0) + 1;
}
console.log(JSON.stringify({ captureFile: captureFile.split('/').pop(), captureSpikes: spikes.length, examinedEvery: step, digitalSpikesInTap: digital.length, xrunMarks: xruns.length, lateSynthMarks: marks.filter((m) => m.kind === 'late_synth').length, onsetOffsetsMs: pairs.map((p) => +(p[1] / 48).toFixed(1)), microframeSamples: microframe, classes, shiftSamples: Object.fromEntries(Object.entries(shifts).sort((a, b) => b[1] - a[1]).slice(0, 14)) }));
