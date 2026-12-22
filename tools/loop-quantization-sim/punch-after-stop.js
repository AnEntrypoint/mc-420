'use strict';

const { setPhaseQuantum } = require('./link');
const W = require('./world');
const { makePair } = require('./world');
const { measureRate } = require('./varispeed-record');

const kMasterBpm = 120.0;
const kMasterTakeMs = 2000;
const kShortTakeMs = 1600;
const kAfterStopMs = 150;
const kSettleMs = 900;
const kMeasureMs = 300;
const kRateTolerance = 0.02;

function playedRate(punchAtStop, punchAfterStop, legacy) {
  setPhaseQuantum(128.0);
  const { a } = makePair(kMasterBpm);
  a.legacyPunchAtTakeEnd = legacy;
  const step = ms => { const n = W.msToSimSamples(ms); for (let i = 0; i < n; i++) W.stepOneSample(a); };
  const tap = pad => { W.onPadPress(a, pad); W.onPadRelease(a, pad); };

  step(370);
  tap(0);
  step(kMasterTakeMs);
  tap(0);
  step(600);
  if (a.masterLenSamples <= 0) throw new Error('master loop never established');

  tap(1);
  step(kShortTakeMs);
  a.manualSpeedMul = punchAtStop;
  step(5);
  tap(1);
  step(kAfterStopMs);
  if (a.loopers[1].dsp.gate < 0.5) throw new Error('the take ended at the stop press, so nothing runs on');
  a.manualSpeedMul = punchAfterStop;
  step(kSettleMs);
  if (a.loopers[1].dsp.gate > 0.5) throw new Error('the take never ended');
  a.manualSpeedMul = 1.0;
  step(50);
  return measureRate(a, 1, W.msToSimSamples(kMeasureMs));
}

function main() {
  const legacy = process.argv.includes('--legacy');
  const cases = [
    { name: 'half speed pressed after the stop press', at: 1.0, after: 0.5, wanted: 1.0 },
    { name: 'double speed pressed after the stop press', at: 1.0, after: 2.0, wanted: 1.0 },
    { name: 'half speed held at the stop press, released after it', at: 0.5, after: 1.0, wanted: 0.5 },
    { name: 'double speed held at the stop press, released after it', at: 2.0, after: 1.0, wanted: 2.0 },
    { name: 'half speed held through the stop press and the take end', at: 0.5, after: 0.5, wanted: 0.5 },
    { name: 'no punch', at: 1.0, after: 1.0, wanted: 1.0 },
  ];
  let failed = 0;
  for (const c of cases) {
    const rate = playedRate(c.at, c.after, legacy);
    const ok = Math.abs(rate - c.wanted) <= kRateTolerance;
    if (!ok) failed++;
    console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${c.name}: plays at ${rate.toFixed(4)}, wanted ${c.wanted.toFixed(4)}`);
  }
  console.log(failed === 0 ? 'punch after stop: PASS' : `punch after stop: FAIL (${failed})`);
  process.exit(failed === 0 ? 0 : 1);
}

if (require.main === module) main();
module.exports = { playedRate };
