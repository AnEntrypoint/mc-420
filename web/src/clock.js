import { sendBytes, onBinary, on, wire } from './wire.js';

const BURST = 30, BURST_GAP_MS = 40, SETTLED = 70, SETTLING_GAP_MS = 200, STEADY_GAP_MS = 1000, KEEP_MS = 120000, DRIFT_US_PER_MS = 0.03, SLEW_US_PER_MS = 1.5;
const samples = [];
let target = null, offset = null, slewedAt = 0, pings = 0, timer = 0, doubtUs = null;

function ping() {
  const m = new DataView(new ArrayBuffer(9));
  m.setUint8(0, 2);
  m.setFloat64(1, performance.now(), true);
  sendBytes(new Uint8Array(m.buffer));
  pings++;
}

function schedule() {
  clearTimeout(timer);
  if (!wire.open || document.visibilityState !== 'visible') return;
  ping();
  timer = setTimeout(schedule, pings < BURST ? BURST_GAP_MS : pings < SETTLED ? SETTLING_GAP_MS : STEADY_GAP_MS);
}

onBinary(2, (data) => {
  const back = performance.now(), v = new DataView(data), sent = v.getFloat64(1, true), device = Number(v.getBigInt64(9, true));
  samples.push({ at: back, trip: back - sent, least: device - back * 1000, most: device - sent * 1000 });
  while (samples.length > 150 || samples[0].at < back - KEEP_MS) samples.shift();
  let least = -Infinity, most = Infinity;
  for (const s of samples) {
    const drift = (back - s.at) * DRIFT_US_PER_MS;
    least = Math.max(least, s.least - drift);
    most = Math.min(most, s.most + drift);
  }
  target = (least + most) / 2;
  doubtUs = Math.abs(most - least) / 2;
  if (offset === null || Math.abs(target - offset) > 20000 || pings <= BURST) offset = target;
});

export const clock = {
  ready: () => offset !== null,
  deviceUs(localMs) {
    const most = Math.max(0, localMs - slewedAt) * SLEW_US_PER_MS;
    if (offset !== target) offset += Math.max(-most, Math.min(most, target - offset));
    slewedAt = Math.max(slewedAt, localMs);
    return localMs * 1000 + offset;
  },
  doubtMs: () => (doubtUs === null ? null : doubtUs / 1000),
  tripMs: () => (samples.length ? samples.map((s) => s.trip).sort((a, b) => a - b)[samples.length >> 1] : null),
  offsetUs: () => offset,
};

export function startClock() {
  const restart = () => { pings = 0; schedule(); };
  on('open', () => { samples.length = 0; restart(); });
  document.addEventListener('visibilitychange', restart);
}
