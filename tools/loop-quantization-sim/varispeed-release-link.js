'use strict';

const { setPhaseQuantum, setTempoContinuous } = require('./link');
const W = require('./world');
const { makePair, advancePair, msToSimSamples, SIM_SAMPLE_RATE } = W;
const { wrapAbs } = require('./looper');

const kMasterBpm = 120.0;
const kLinkTempoQuantization = 1.0 + 2.0e-6;
const kTakeMs = 2000;
const kPunchMs = 1000;
const kWatchMs = 400;
const kSnapToleranceSamples = 1.0;

function absPosOf(w, looper) {
  const d = w.loopers[looper].dsp;
  const len = Math.max(1, d.wlen);
  return wrapAbs(d.beatScale * (w.masterPhaseSamples - d.rsm) + w.loopers[looper].ps_latencybias + d.coff, len);
}

function headError(w, looper) {
  const d = w.loopers[looper].dsp;
  const len = Math.max(1, d.wlen);
  const half = len * 0.5;
  return Math.abs(wrapAbs(d.rpos - absPosOf(w, looper) + half, len) - half);
}

function run(legacy) {
  setPhaseQuantum(128.0);
  const { session, a, b } = makePair(kMasterBpm);
  a.legacyLinkVarispeed = legacy;
  b.legacyLinkVarispeed = legacy;

  advancePair(a, b, msToSimSamples(370));
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  advancePair(a, b, msToSimSamples(kTakeMs));
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  advancePair(a, b, msToSimSamples(800));
  if (a.masterLenSamples <= 0) throw new Error('master loop never established');

  setTempoContinuous(session, kMasterBpm * kLinkTempoQuantization, (a.t / SIM_SAMPLE_RATE) * 1000);
  advancePair(a, b, msToSimSamples(400));
  const effBefore = W.effSpeedNow(a);

  a.manualSpeedMul = 0.5;
  advancePair(a, b, msToSimSamples(kPunchMs));
  const errHeld = headError(a, 0);
  a.manualSpeedMul = 1.0;

  let worstAfter = 0;
  const watch = msToSimSamples(kWatchMs);
  for (let i = 0; i < watch; i++) {
    W.stepOneSample(a); W.stepOneSample(b);
    worstAfter = Math.max(worstAfter, headError(a, 0));
  }
  return { effBefore, errHeld, worstAfter };
}

function main() {
  const wantLegacy = process.argv.includes('--legacy');
  const r = run(wantLegacy);
  console.log('varispeed release under Link: the read head returns to the grid position on the release sample');
  console.log(`  session tempo ${kMasterBpm}*${kLinkTempoQuantization} (Link tempo quantization), effSpeed ${r.effBefore}`);
  console.log(`  head offset while 0.5x held ${r.errHeld.toFixed(1)} samples, worst after release ${r.worstAfter.toFixed(3)} samples`);
  let failed = 0;
  if (r.effBefore === 1.0) {
    console.log('  FAIL: the Link tempo ratio is exactly 1.0, so this gate exercises nothing');
    failed++;
  }
  if (r.errHeld < 100) {
    console.log('  FAIL: the punch did not move the read head off the grid, so this gate exercises nothing');
    failed++;
  }
  if (r.worstAfter > kSnapToleranceSamples) {
    console.log(`  FAIL: after release the read head trails the grid by up to ${r.worstAfter.toFixed(1)} samples (catch-up glide)`);
    failed++;
  }
  console.log(failed === 0 ? 'varispeed release under Link: PASS' : `varispeed release under Link: FAIL (${failed})`);
  process.exit(failed === 0 ? 0 : 1);
}

if (require.main === module) main();
module.exports = { run };
