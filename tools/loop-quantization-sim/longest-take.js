'use strict';

const W = require('./world');

const kLongest = W.SIM_LONGEST_LOOP;
let failed = 0;

function check(ok, what) {
  console.log((ok ? 'PASS ' : 'FAIL ') + what);
  if (!ok) failed++;
}

function advance(w, ms) {
  const n = W.msToSimSamples(ms);
  for (let i = 0; i < n; i++) W.stepOneSample(w);
}

function press(w, looper) {
  W.onPadPress(w, looper);
  W.onPadRelease(w, looper);
}

{
  const w = W.createWorld({ looperCount: 4, initialLinkBpm: 120 });
  press(w, 0);
  advance(w, 61000);
  const lp = w.loopers[0];
  check(!lp.recording && lp.playing && lp.finishTargetPending === 0, 'a first take left running closes itself at the longest loop and plays');
  check(w.masterLenSamples === kLongest && lp.dsp.wlen === kLongest, 'its length is the whole take');
}

for (const quantAllBeats of [true, false]) {
  const w = W.createWorld({ looperCount: 4, initialLinkBpm: 120, quantAllBeats });
  press(w, 0);
  advance(w, 4000);
  press(w, 0);
  advance(w, 1000);
  press(w, 1);
  advance(w, 58500);
  press(w, 1);
  advance(w, 5000);
  const lp = w.loopers[1];
  const beats = lp.dsp.wlen / (w.masterLenSamples / w.recordedBeats);
  const phrases = quantAllBeats ? beats / w.recordedBeats : Math.log2(beats);
  check(!lp.recording && lp.finishTargetPending === 0, 'a take near the limit finishes, all beats ' + quantAllBeats);
  check(lp.dsp.wlen <= kLongest && Math.abs(phrases - Math.round(phrases)) < 0.01, 'and lands on the grid: ' + beats.toFixed(3) + ' beats');
}

console.log(failed ? 'FAIL' : 'PASS');
process.exit(failed ? 1 : 0);
