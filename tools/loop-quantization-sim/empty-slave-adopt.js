'use strict';

const W = require('./world');
const { setPhaseQuantum, LINK_PHASE_QUANTUM, beatAtTime, LINK_QUANTUM } = require('./link');
const { makeJoinPair, advancePairMs, initRemoteTransport } = require('./remote-join');

const kHoldMs = 2000;
const kPeerHoldMs = 2300;
const kSettleMs = 1500;
const kTickMs = 250;
const kOriginToleranceBeats = 1e-3;
const kPhaseToleranceBeats = 0.02;

function circularGap(a, b, period) {
  const d = ((a - b) % period + period) % period;
  return Math.min(d, period - d);
}

function main() {
  const announces = !process.argv.includes('--no-announce');
  setPhaseQuantum(LINK_PHASE_QUANTUM);
  const { session, a, b } = makeJoinPair();
  a.sharesGrid = announces;
  b.sharesGrid = true;
  initRemoteTransport(b, true);

  advancePairMs(a, b, 300);
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  const pressA = a.loopers[0].recordStartT;
  advancePairMs(a, b, kHoldMs);
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  advancePairMs(a, b, kTickMs);

  const originGap = () => circularGap(beatAtTime(session, (pressA / W.SIM_SAMPLE_RATE) * 1000), a.recordedBeats, LINK_QUANTUM);
  const originAtPublish = originGap();
  const tempoAtPublish = session.tempo;
  const publishOk = b.linkSnapHeld.synced && Math.abs(b.linkSnapHeld.bpm - a.recordedBpm) < 0.05 && originAtPublish <= kOriginToleranceBeats;

  advancePairMs(a, b, 1000);
  W.onPadPress(b, 0); W.onPadRelease(b, 0);
  advancePairMs(a, b, kPeerHoldMs);
  W.onPadPress(b, 0); W.onPadRelease(b, 0);
  advancePairMs(a, b, kSettleMs);

  const expectedLen = Math.round(a.recordedBeats * 60 / tempoAtPublish * W.SIM_SAMPLE_RATE);
  const gridOk = b.recordedBeats === a.recordedBeats && Math.abs(b.recordedBpm - tempoAtPublish) < 1e-6
      && b.masterLenSamples === expectedLen && b.borrowedGrid;
  const originAfterOwnTake = originGap();
  const keepOk = originAfterOwnTake <= kOriginToleranceBeats && Math.abs(session.tempo - tempoAtPublish) < 1e-6
      && !b.link.local.weOwnTempo;

  const P = Math.max(1, a.recordedBeats);
  const linkPhaseBeats = ((beatAtTime(session, (b.t / W.SIM_SAMPLE_RATE) * 1000) % P) + P) % P;
  const lenB = b.masterLenSamples;
  const phaseGapBeats = lenB > 0 ? circularGap(b.masterPhaseSamples, (linkPhaseBeats / P) * lenB, lenB) / (lenB / P) : NaN;
  const phaseOk = phaseGapBeats <= kPhaseToleranceBeats;

  let failed = 0;
  console.log(`empty slave adopts the peer grid and keeps it${announces ? '' : ' (control: the peer does not announce)'}`);
  console.log(`  publish: B sees bpm ${b.linkSnapHeld.bpm.toFixed(3)}, origin gap ${originAtPublish.toFixed(5)} beats ${publishOk ? 'ok' : 'FAIL'}`);
  console.log(`  B's take: ${b.recordedBeats} beats at ${b.recordedBpm.toFixed(3)} bpm (A ${a.recordedBeats} at ${tempoAtPublish.toFixed(3)}), len ${b.masterLenSamples} of ${expectedLen} ${gridOk ? 'ok' : 'FAIL'}`);
  console.log(`  network after B's take: tempo ${session.tempo.toFixed(3)}, origin gap ${originAfterOwnTake.toFixed(5)} beats ${keepOk ? 'ok' : 'FAIL'}`);
  console.log(`  B loop phase vs Link grid: ${Number.isFinite(phaseGapBeats) ? phaseGapBeats.toFixed(3) : 'n/a'} beats (tolerance ${kPhaseToleranceBeats}) ${phaseOk ? 'ok' : 'FAIL'}`);
  if (!publishOk) failed++;
  if (!gridOk) failed++;
  if (!keepOk) failed++;
  if (!phaseOk) failed++;
  console.log(failed === 0 ? 'empty slave adopt: PASS' : `empty slave adopt: FAIL (${failed})`);
  process.exit(failed === 0 ? 0 : 1);
}

if (require.main === module) main();
module.exports = { main };
