import { sendBytes, onBinary, on, wire } from './wire.js';

const BURST = 10, BURST_GAP_MS = 45, STEADY_GAP_MS = 2000, KEEP_MS = 90000, DRIFT_US_PER_MS = 0.03, SLEW_US_PER_MS = 1.5;
const samples = [];
let target = null, offset = null, slewedAt = 0, pings = 0, timer = 0, best = null;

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
  timer = setTimeout(schedule, pings < BURST ? BURST_GAP_MS : STEADY_GAP_MS);
}

onBinary(2, (data) => {
  const back = performance.now(), v = new DataView(data), sent = v.getFloat64(1, true), device = Number(v.getBigInt64(9, true));
  samples.push({ at: back, trip: back - sent, offset: device - (sent + back) * 500 });
  while (samples.length > 60 || samples[0].at < back - KEEP_MS) samples.shift();
  const doubt = (s) => s.trip * 500 + (back - s.at) * DRIFT_US_PER_MS;
  best = samples.reduce((a, b) => (doubt(b) < doubt(a) ? b : a));
  target = best.offset;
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
  doubtMs: () => (best ? best.trip / 2 : null),
  tripMs: () => (samples.length ? samples.map((s) => s.trip).sort((a, b) => a - b)[samples.length >> 1] : null),
  offsetUs: () => offset,
};

export function startClock() {
  const restart = () => { pings = 0; schedule(); };
  on('open', () => { samples.length = 0; restart(); });
  document.addEventListener('visibilitychange', restart);
}
