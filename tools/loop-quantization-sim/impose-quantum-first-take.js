'use strict';

const W = require('./world');
const { setPhaseQuantum, LINK_PHASE_QUANTUM } = require('./link');
const { makeJoinPair, advancePairMs, initRemoteTransport } = require('./remote-join');

const kWatchMs = 4000;
const kPollMs = 20;
const kImposeMs = 60;
const kTolerancePosBeats = 0.02;
const kCases = [3, 5, 12, 24];

function firstTake(beats, legacy) {
  setPhaseQuantum(LINK_PHASE_QUANTUM);
  const { session, a, b } = makeJoinPair();
  a.legacyImposeQuantum = legacy;
  b.legacyImposeQuantum = legacy;
  a.quantAllBeats = true;
  a.joinSnapEnabled = false;
  session.beatOriginBeat += 19.5;
  initRemoteTransport(b, true);
  advancePairMs(a, b, 300);
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  const pressT = a.loopers[0].recordStartT;
  advancePairMs(a, b, beats * 500);
  W.onPadPress(a, 0); W.onPadRelease(a, 0);
  advancePairMs(a, b, kImposeMs);
  let worst = 0;
  for (let ms = 0; ms < kWatchMs; ms += kPollMs) {
    advancePairMs(a, b, kPollMs);
    const len = a.masterLenSamples;
    const due = (a.t - pressT) % len;
    const off = ((a.masterPhaseSamples - due) % len + len) % len;
    const gapBeats = Math.min(off, len - off) / (len / a.recordedBeats);
    if (gapBeats > worst) worst = gapBeats;
  }
  return { recorded: a.recordedBeats, worst };
}

function main() {
  const legacy = process.argv.includes('--legacy');
  let failed = 0;
  console.log('first take with a peer: the loop stays where the press put it after the Link origin is imposed' + (legacy ? ' (LEGACY IMPOSE QUANTUM)' : ''));
  for (const beats of kCases) {
    const r = firstTake(beats, legacy);
    const ok = r.recorded === beats && r.worst <= kTolerancePosBeats;
    console.log('  ' + beats + '-beat first take: recorded ' + r.recorded + ' beats, worst distance from the press grid ' + r.worst.toFixed(3) + ' beats ' + (ok ? 'ok' : 'FAIL'));
    if (!ok) failed++;
  }
  console.log(failed === 0 ? 'impose quantum: PASS' : 'impose quantum: FAIL (' + failed + ')');
  process.exit(failed === 0 ? 0 : 1);
}

if (require.main === module) main();
module.exports = { firstTake };
