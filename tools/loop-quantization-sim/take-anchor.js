'use strict';

const W = require('./world');

const kToleranceSamples = 2;

function tap(w, pad) { W.onPadPress(w, pad); W.onPadRelease(w, pad); }
function wait(w, ms) { W.advance(w, W.msToSimSamples(ms)); }

function offItsPress(w, pad) {
  const lp = w.loopers[pad];
  let worst = 0;
  for (let k = 0; k < 40; k++) {
    wait(w, 97);
    const len = lp.dsp.wlen;
    const due = ((w.t - 1 - lp.recordStartT + lp.ps_latencybias) % len + len) % len;
    const d = ((lp.dsp.rpos - due) % len + len) % len;
    worst = Math.max(worst, Math.min(d, len - d));
  }
  return worst;
}

function outlivesItsGrid() {
  const w = W.createWorld({ looperCount: 4 });
  wait(w, 300);
  tap(w, 0); wait(w, 2000); tap(w, 0); wait(w, 3100);
  tap(w, 1); wait(w, 700);
  W.onPadPress(w, 0); wait(w, 2400); W.onPadRelease(w, 0); wait(w, 500);
  const gridGone = w.masterLenSamples === 0 && w.loopers[1].recording;
  wait(w, 1000); tap(w, 1); wait(w, 1000);
  return { gridGone, worst: [offItsPress(w, 1)] };
}

function beforeAnyGrid(first) {
  const w = W.createWorld({ looperCount: 4 });
  wait(w, 300);
  tap(w, 0); wait(w, 700); tap(w, 1); wait(w, 1300);
  tap(w, first); wait(w, 2900); tap(w, 1 - first); wait(w, 6000);
  return { gridGone: true, worst: [offItsPress(w, 0), offItsPress(w, 1)] };
}

let failures = 0;
for (const [name, got] of [
  ['a take that outlives its grid plays from its press', outlivesItsGrid()],
  ['two takes before any grid, the older ends first', beforeAnyGrid(0)],
  ['two takes before any grid, the younger ends first', beforeAnyGrid(1)],
]) {
  const ok = got.gridGone && got.worst.every((v) => v <= kToleranceSamples);
  if (!ok) failures++;
  console.log(`${ok ? 'PASS' : 'FAIL'} ${name}: off by ${got.worst.map((v) => v.toFixed(2)).join(', ')} samples`);
}
process.exit(failures ? 1 : 0);
