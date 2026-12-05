const fs = require('fs');
const zlib = require('zlib');
const [tag, dir] = process.argv.slice(2);
const at = (name) => dir + '/' + tag + '.' + name;
const piText = fs.readFileSync(at('pi.txt'), 'utf8');
const marks = {};
for (const m of piText.matchAll(/(T[0-3])=([0-9.]+)/g)) marks[m[1]] = Number(m[2]);
const flood = Number((piText.match(/flood=(\d+)/) || [0, 0])[1]);
const capStart = Number(fs.readFileSync(at('cap_start'), 'utf8'));
const winStart = Number(fs.readFileSync(at('window_start'), 'utf8'));
const windowOffset = winStart - capStart;
const sr = 48000;

const mon = zlib.gunzipSync(fs.readFileSync(at('mon.gz'))).toString().split('\n');
const submitted = new Map();
let inflight = 0, last = null, tsFirst = null, tsLast = null, urbs = 0;
const lost = [];
const byDepth = {};
for (const line of mon) {
  const f = line.trim().split(/\s+/);
  if (f.length < 5) continue;
  const id = f[0], ts = Number(f[1]), kind = f[2], st = f[3].split(':'), packets = Number(f[4]);
  if (tsFirst === null) tsFirst = ts;
  tsLast = ts;
  if (kind === 'S') { submitted.set(id, inflight); inflight++; continue; }
  if (kind !== 'C') continue;
  inflight = Math.max(0, inflight - 1);
  const start = Number(st[2]);
  const q = submitted.get(id);
  submitted.delete(id);
  if (last !== null && q !== undefined) {
    let gap = start - last - packets;
    while (gap > 8192) gap -= 16384;
    while (gap < -8192) gap += 16384;
    const d = Math.min(q, 8);
    byDepth[d] = byDepth[d] || { urbs: 0, gapped: 0 };
    byDepth[d].urbs++;
    urbs++;
    if (gap > 0) { byDepth[d].gapped++; lost.push({ t: ts / 1e6, frames: gap, q: d }); }
  }
  last = start;
}

const cap = fs.readFileSync(at('cap.resc.raw'));
const n = Math.floor(cap.length / 4);
const v = new Float64Array(n);
for (let i = 0; i < n; i++) v[i] = cap.readInt32LE(i * 4) / 2147483648;
const d2 = new Float64Array(n);
for (let i = 2; i < n; i++) d2[i] = Math.abs(v[i] - 2 * v[i - 1] + v[i - 2]);
const W = 480, MIN = 48;
let sq = 0;
for (let i = 0; i < W && i < n; i++) sq += d2[i] * d2[i];
const spikes = [];
let lastSpike = -1e9;
for (let i = W; i < n; i++) {
  const local = Math.sqrt(Math.max(0, sq) / W) + 1e-9;
  if (d2[i] > 8 * local && d2[i] > 0.02 && i - lastSpike > MIN) { spikes.push(i / sr); lastSpike = i; }
  sq += d2[i] * d2[i] - d2[i - W] * d2[i - W];
}

const firstAtLeast = (arr, x) => { let lo = 0, hi = arr.length; while (lo < hi) { const m = (lo + hi) >> 1; if (arr[m] < x) lo = m + 1; else hi = m; } return lo; };
const TOL = 0.005;
const nearestSpike = (x) => {
  const k = firstAtLeast(spikes, x - TOL);
  if (k >= spikes.length || spikes[k] > x + TOL) return null;
  return spikes[k];
};
const matchCount = (L) => {
  let c = 0;
  for (const e of lost) if (nearestSpike(e.t + L) !== null) c++;
  return c;
};

const T1 = marks.T1;
let best = { L: 0, c: -1 };
const lo = windowOffset + 10 - T1, hi = windowOffset + 90 - T1;
for (let L = lo; L <= hi; L += 0.0005) {
  const c = matchCount(L);
  if (c > best.c) best = { L, c };
}
const shifts = [];
for (let d = 3; d <= 12; d++) shifts.push(d, -d);
const nullCounts = shifts.map((d) => matchCount(best.L + d));
const nullMean = nullCounts.reduce((a, b) => a + b, 0) / nullCounts.length;

const matchLines = [];
const deltas = [];
for (const e of lost) {
  const s = nearestSpike(e.t + best.L);
  if (s !== null) { deltas.push((s - (e.t + best.L)) * 1000); matchLines.push(`${e.t.toFixed(6)} ${(s - best.L).toFixed(6)} frames=${e.frames} q=${e.q}`); }
}
fs.writeFileSync(at('matches.txt'), matchLines.join('\n') + '\n');
deltas.sort((a, b) => a - b);

const lostTimes = lost.map((e) => e.t).sort((a, b) => a - b);
const lostNear = (x) => {
  const k = firstAtLeast(lostTimes, x - TOL);
  return k < lostTimes.length && lostTimes[k] <= x + TOL;
};
const spikesExplained = (L) => spikes.filter((s) => lostNear(s - L)).length;
const spikesExplainedNow = spikesExplained(best.L);
const spikesExplainedNull = shifts.map((d) => spikesExplained(best.L + d));
const spikesExplainedNullMean = spikesExplainedNull.reduce((a, b) => a + b, 0) / spikesExplainedNull.length;

const f0 = marks.T1 + best.L, f1 = marks.T2 + best.L;
const floodDur = f1 - f0;
const inFlood = spikes.filter((s) => s >= f0 && s <= f1).length;
const capDur = n / sr;
const result = {
  tag, flood, windowOffsetS: +windowOffset.toFixed(3),
  bestLagS: +best.L.toFixed(4), lagSearchS: [+lo.toFixed(2), +hi.toFixed(2)],
  usbmon: { urbs, lostFrameEvents: lost.length, lostFrames: lost.reduce((a, e) => a + e.frames, 0), byQueueDepth: byDepth, tsFirstS: +(tsFirst / 1e6).toFixed(3), tsLastS: +(tsLast / 1e6).toFixed(3), piT0: marks.T0, piT3: marks.T3 },
  capture: { seconds: +capDur.toFixed(2), spikes: spikes.length, spikesPerMinute: +(spikes.length / capDur * 60).toFixed(1), floodWindowS: +floodDur.toFixed(2), spikesInFlood: inFlood, spikesPerMinuteFlood: +(inFlood / floodDur * 60).toFixed(1), spikesPerMinuteRest: +((spikes.length - inFlood) / (capDur - floodDur) * 60).toFixed(1) },
  match: { tolMs: TOL * 1000, matchedLostFrameEvents: best.c, nullMeanMatches: +nullMean.toFixed(2), nullMax: Math.max(...nullCounts), matchedFraction: lost.length ? +(best.c / lost.length).toFixed(3) : null, deltaMsMedian: deltas.length ? +deltas[deltas.length >> 1].toFixed(2) : null, spikesWithLostFrameWithinTol: spikesExplainedNow, spikesExplainedNullMean: +spikesExplainedNullMean.toFixed(2), spikesExplainedFraction: spikes.length ? +(spikesExplainedNow / spikes.length).toFixed(3) : null }
};
console.log(JSON.stringify(result, null, 1));
