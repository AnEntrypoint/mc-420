'use strict';

const { initLooperDsp, stepSample, MAXLEN } = require('./looper');
const { createLinkWorld, LINK_QUANTUM, beatAtTime, phaseAtTime, requestPhaseImpose, applyPendingPhaseImpose, countOtherConnectedFromSession, createLinkSession, createLinkPeer, registerPeer } = require('./link');

const PARAM_DEFAULTS = Object.freeze({
  'cmd/input1_recordable': 1.0,
  'cmd/input2_recordable': 1.0,
  'fx/reverb': 0.0,
  'fx/delay': 0.0,
  'fx/time': 0.5,
  'fx/hp': 0.0,
  'fx/lpres': 0.0,
  'fx/lp': 1.0,
  'fx/pitch': 0.0,
  'fx/dubgate/amt': 0.0,
  'fx/dubgate/pattern': 0.0,
  'fx/dublfo/rate': 0.3,
  'fx/dublfo/depth': 0.0,
  'fx/dublfo/shape': 0.0,
  'fx/dublfo/target': 0.0,
  'fx/dublfo/phase': 0.0,
  'fx/shuffle/mode': 0.0,
  'fx/gate/mode': 0.0,
  'cmd/master_len': 0.0,
  'cmd/recorded_bpm': 0.0,
  'cmd/recorded_beats': 0.0,
  'cmd/clearall': 0.0,
  'cmd/halfspeed': 0.0,
  'cmd/doublespeed': 0.0,
  'cmd/sustain': 0.0,
});

const WHOLE_BEAT_SNAP_BEATS = 0.4;
const NEAR_CUT_BEATS = 1.0;
const SCALE = 100;
const SIM_SAMPLE_RATE = 48000 / SCALE;
const SIM_MAXLEN = Math.round(MAXLEN / SCALE);
const SIM_LONGEST_LOOP = Math.round((MAXLEN - 244) / SCALE);
const kHoldEraseSamples = Math.round((1000 / 1000) * SIM_SAMPLE_RATE);
const kFinishSettleTimeoutSamples = Math.round((500 / 1000) * SIM_SAMPLE_RATE);
const kBlockSizeSimSamples = 64 / SCALE;

function msToSimSamples(ms) {
  return Math.round((ms / 1000) * SIM_SAMPLE_RATE);
}

const kCandidates = [1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 128.0];
const kExponentQuantBeats = [0.25, 0.5, 1, 2, 4, 8, 16, 32, 64];

function nearestExponentQuantBeats(takeBeats, minBeats = kExponentQuantBeats[0]) {
  let best = 0;
  for (const q of kExponentQuantBeats) {
    if (q < minBeats) continue;
    if (best === 0 || Math.abs(takeBeats - q) < Math.abs(takeBeats - best)) best = q;
  }
  return best;
}

function beatsThatFitALoop(beats, samplesPerBeat, step, listOnly) {
  const most = (SIM_LONGEST_LOOP + 0.5) / samplesPerBeat;
  if (beats <= most) return beats;
  if (!listOnly) return Math.max(step, Math.floor(most / step) * step);
  while (beats > most && beats > kExponentQuantBeats[0]) beats *= 0.5;
  return beats;
}

const kLinkFastestBpm = 999.0;
const kShortestFirstLoopSeconds = 60.0 / kLinkFastestBpm;

function abandonTake(w, lp) {
  lp.ps_rec = 0;
  lp.recording = false;
  lp.hasContent = false;
  lp.playing = false;
  lp.ps_play = 0;
  lp.armBeatAbs = null;
  lp.finishTargetPending = 0;
  lp.pauseOthersOnFinish = false;
  lp.ps_finishtarget = snapshotWriteIdx(w, w.loopers.indexOf(lp));
  lp.wrapLenStaleAfterWipe = true;
  lp.ps_erase = 1;
  lp.eraseReleaseAtT = w.t + msToSimSamples(50);
  lp.ps_finishreq = 1;
  lp.finishReqReleaseAtT = w.t + msToSimSamples(50);
}

function deriveTempoQuant(seconds, anchorBpm, powersOfTwoOnly = false) {
  const anchor = (anchorBpm !== undefined && anchorBpm > 1.0) ? anchorBpm : 120.0;
  if (seconds <= 0.0) return { bpm: 120.0, beats: 16.0 };
  let best = { bpm: 120.0, beats: 16.0 };
  let bestScore = 1e18;
  let bestInWindow = false;
  const maxBeats = powersOfTwoOnly ? 64 : 128;
  for (let beats = 1; beats <= maxBeats; beats = powersOfTwoOnly ? beats * 2 : beats + 1) {
    const bpm = (60.0 * beats) / seconds;
    const inWindow = bpm >= anchor * 0.5 && bpm <= anchor * 2.0;
    const score = Math.abs(Math.log2(bpm / anchor));
    const better = (inWindow && !bestInWindow)
      || (inWindow === bestInWindow && score < bestScore);
    if (better) {
      best = { bpm, beats };
      bestScore = score;
      bestInWindow = inWindow;
    }
  }
  return best;
}

function pickAnchorGridBeats(takeLenBeats) {
  const eps = 0.01;
  if (takeLenBeats > 16.0 + eps) return 16.0;
  if (takeLenBeats > 8.0 + eps) return 8.0;
  if (takeLenBeats > 4.0 + eps) return 4.0;
  if (takeLenBeats > 2.0 + eps) return 2.0;
  if (takeLenBeats > 1.0 + eps) return 1.0;
  if (takeLenBeats > 0.5 + eps) return 0.5;
  if (takeLenBeats > 0.25 + eps) return 0.25;
  return 0.125;
}

function ladderAnchorBeats(phraseBeats, takeLenBeats) {
  const eps = 0.01;
  let anchor = phraseBeats;
  while (anchor * 0.5 >= 1.0 && anchor > takeLenBeats + eps) anchor *= 0.5;
  if (anchor > takeLenBeats + eps) anchor = 1.0;
  return anchor;
}

function snapBeatsToPow2(continuousBeats) {
  let best = kCandidates[0];
  let bestDist = 1e18;
  for (const beats of kCandidates) {
    const dist = Math.abs(Math.log2(beats) - Math.log2(Math.max(continuousBeats, 0.001)));
    if (dist < bestDist) { bestDist = dist; best = beats; }
  }
  return best;
}

function createLooperControl() {
  return {
    held: false, holdStartT: 0, erased: false, eraseReleaseAtT: 0,
    finishReqReleaseAtT: 0, armedOnPress: false, playing: false, hasContent: false,
    wrapLenStaleAfterWipe: false, recording: false,
    finishTargetPending: 0, finishPendingSinceT: 0, recordStartT: 0,
    shiftHeldDuringTake: false, pauseOthersOnFinish: false,
    ps_rec: 0, ps_play: 0, ps_finishreq: 0, ps_finishtarget: 0, ps_latencybias: 0,
    ps_erase: 0,
    armBeatAbs: null,
    dsp: initLooperDsp(),
  };
}

function createWorld(opts) {
  const looperCount = (opts && opts.looperCount) || 4;
  const linkWorld = createLinkWorld((opts && opts.initialLinkBpm) || 120.0);
  const w = {
    t: 0,
    looperCount,
    loopers: Array.from({ length: looperCount }, () => createLooperControl()),
    masterLenSamples: 0,
    masterLooper: -1,
    recordedBpm: 0,
    recordedBeats: 0,
    masterPhaseSamples: 0.0,
    masterPhasePrev: -1,
    ps_clearall: 0,
    params: Object.assign({}, PARAM_DEFAULTS),
    shiftHeld: false,
    manualSpeedMul: 1.0,
    link: linkWorld,
    log: [],
    events: [],
    linkPhaseTrim: 0.0,
    phaseLockEnabled: true,
    loopPhaseCapture: true,
    absolutePhaseFold: false,
    varispeedOnAnchor: true,
    resnapOnReconnect: true,
    resnapAfterRebase: true,
    joinSnapEnabled: true,
    quantAllBeats: (opts && opts.quantAllBeats) === true,
    beatsGuessEnabled: false,
    tempoScaleInverted: false,
    deferBeatsWrite: false,
    pendingBeats: null,
    creationSnapPending: false,
    seenRebaseSeq: 0,
    wasLinkSynced: false,
    linkPhaseErrBeats: 0.0,
    linkSnapHeld: null,
    bridgeStaleQuantum: 0,
    legacyImposeQuantum: false,
    lastPublishedPlaying: false,
    weStartedTransport: false,
    lastLinkPhaseMicroBeats: -1,
    lastLinkBpmSeen: 0.0,
    tempoStableSamples: 0,
    prevMasterLen: 0,
    sharesGrid: (opts && opts.sharesGrid) === true,
    borrowedGrid: false,
  };
  refreshLinkSnapshot(w);
  return w;
}

const kSimSpeedup = 48000 / SIM_SAMPLE_RATE;
const kControlTickSamples = SIM_SAMPLE_RATE / 5;
const kLinkPhaseTrimPerSample = 0.00005 * kSimSpeedup;
const kLinkPhaseTrimMax = 0.03;
const kResyncCoeffPerSample = 0.0005 * kSimSpeedup;
const kJoinSnapErrBeats = 0.25;

const kPeerGridFreshSamples = SIM_SAMPLE_RATE * 2.5;

function heardPeerGrid(w) {
  const grids = w.sharesGrid && w.link.session.grids;
  if (!grids) return null;
  for (const [name, grid] of grids) if (name !== w.link.local.name && grid.until >= w.t) return grid;
  return null;
}

function tellGrid(w) {
  if (!w.sharesGrid) return;
  const session = w.link.session;
  session.grids = session.grids || new Map();
  if (w.link.local.connected && w.masterLenSamples > 0 && w.recordedBeats >= 1.0) {
    session.grids.set(w.link.local.name, { bpm: session.tempo, beats: w.recordedBeats, until: w.t + kPeerGridFreshSamples });
  } else {
    session.grids.delete(w.link.local.name);
  }
}

function adoptPeerGrid(w) {
  if (w.masterLenSamples > 0 || w.loopers.some((lp) => lp.recording || lp.hasContent)) return;
  const peer = heardPeerGrid(w);
  if (!peer) return;
  const session = linkAudioRead(w);
  if (!session.synced || !session.phaseValid || Math.abs(session.bpm - peer.bpm) > 1.0
      || Math.abs(session.loopQuantumBeats - peer.beats) > 1e-3) return;
  w.masterLenSamples = Math.round(peer.beats * 60.0 / session.bpm * SIM_SAMPLE_RATE);
  w.recordedBpm = session.bpm;
  w.recordedBeats = peer.beats;
  w.masterLooper = -1;
  w.borrowedGrid = true;
}

function refreshLinkSnapshot(w) {
  const peer = heardPeerGrid(w);
  w.link.local.foldBeats = w.loopPhaseCapture ? (w.bridgeStaleQuantum || beatsFoldBasis(w) || (peer ? peer.beats : 0)) : 0;
  const snap = w.link.local.audioRead((w.t / SIM_SAMPLE_RATE) * 1000);
  snap.captureMicros = (w.t / SIM_SAMPLE_RATE) * 1e6;
  w.linkSnapHeld = snap;
  return snap;
}

function imposePhase(w, beat, atMs) {
  const quantum = phaseImposeQuantumBeats(w);
  if (!w.legacyImposeQuantum) w.bridgeStaleQuantum = 0;
  requestPhaseImpose(w.link.session, beat, atMs, quantum, w.link.local);
}

function wakeControlForImpose(w) {
  const pending = w.link.session.pendingPhaseImpose;
  if (!pending || pending.owner !== w.link.local) return;
  applyPendingPhaseImpose(w.link.session);
  if (w.resnapAfterRebase && w.seenRebaseSeq !== w.link.session.rebaseSeq) {
    w.seenRebaseSeq = w.link.session.rebaseSeq;
    w.creationSnapPending = true;
  }
  refreshLinkSnapshot(w);
}

function beatsFoldBasis(w) {
  if (w.recordedBeats >= 1.0) return w.recordedBeats;
  return w.beatsGuessEnabled ? 16.0 : 0.0;
}

function phaseImposeQuantumBeats(w) {
  return w.recordedBeats >= 1.0 ? w.recordedBeats : 16.0;
}

function linkTargetSamplesAt(w, nowMicros) {
  const s = w.linkSnapHeld;
  if (!s || !s.phaseValid || !(s.quantumMicroBeats > 0) || !(s.captureMicros > 0)) return null;
  let elapsed = nowMicros - s.captureMicros;
  if (elapsed < 0) elapsed = 0;
  if (elapsed > 4e6) elapsed = 4e6;
  const phaseMicroBeats = s.beatPhaseMicroBeats + elapsed * (s.bpm / 60.0);
  const beats = beatsFoldBasis(w);
  if (!(beats >= 1.0)) return null;
  const oneBeat = w.masterLenSamples / beats;
  let loopBeatPos;
  if (s.loopQuantumBeats > 0 && !w.legacyImposeQuantum && Math.abs(s.loopQuantumBeats - beats) >= 1e-3) return null;
  if (s.loopQuantumBeats > 0) {
    const beatsAbs = s.loopPhaseMicroBeats / 1e6 + (elapsed / 1e6) * (s.bpm / 60.0);
    loopBeatPos = ((beatsAbs % beats) + beats) % beats;
  } else if (w.absolutePhaseFold === true) {
    loopBeatPos = phaseAtTime(w.link.session, nowMicros / 1000, beats);
  } else {
    let frac = phaseMicroBeats / s.quantumMicroBeats;
    frac -= Math.floor(frac);
    const linkBeat = frac * (s.quantumMicroBeats / 1e6);
    loopBeatPos = ((linkBeat % beats) + beats) % beats;
  }
  return loopBeatPos * oneBeat;
}

function linkAudioRead(w) {
  return w.link.local.audioRead(w.t / SIM_SAMPLE_RATE * 1000);
}

function effSpeedNow(w) {
  const s = w.linkSnapHeld;
  let linkSpeedRatio = 1.0;
  if (s && s.synced && w.recordedBpm > 1.0 && s.bpm > 1.0) {
    linkSpeedRatio = s.bpm / w.recordedBpm;
  }
  return w.manualSpeedMul * linkSpeedRatio;
}

function armOriginBeatAbs(w, rsm) {
  const nowBeat = beatAtTime(w.link.session, (w.t / SIM_SAMPLE_RATE) * 1000);
  if (w.masterLenSamples <= 0) return nowBeat;
  const lenNow = Math.max(1, w.masterLenSamples);
  const oneBeatNow = lenNow / Math.max(1, w.recordedBeats);
  let shift = (w.masterPhaseSamples - rsm) % lenNow;
  if (shift < 0) shift += lenNow;
  if (shift > lenNow / 2) shift -= lenNow;
  return nowBeat - shift / oneBeatNow;
}

function snapshotWriteIdx(w, looper) {
  return w.loopers[looper].dsp.widx;
}
function snapshotWrapLen(w, looper) {
  return w.loopers[looper].dsp.wlen;
}

function toggleQuantAllBeats(w) {
  w.quantAllBeats = !w.quantAllBeats;
  return w.quantAllBeats;
}

function applyRecPlayCycle(w, looper) {
  const lp = w.loopers[looper];
  const timeMs = (w.t / SIM_SAMPLE_RATE) * 1000;
  if (lp.recording) {
    if (lp.finishTargetPending > 0) return;
    lp.hasContent = true;
    lp.wrapLenStaleAfterWipe = false;
    lp.playing = true;
    lp.ps_play = 1;
    const dryBias = kBlockSizeSimSamples + (w.alsaRoundTripSamples || 0);
    const foldFraction = w.foldFraction !== undefined ? w.foldFraction : (lp.shiftHeldDuringTake ? 1 : 0);
    const measuredFoldExtra = w.resampleMeasuredExtra !== undefined ? w.resampleMeasuredExtra : kBlockSizeSimSamples;
    const latencyBias = dryBias * (1 - foldFraction) + (dryBias + measuredFoldExtra) * foldFraction;
    lp.ps_latencybias = latencyBias;
    w.masterLenSamples = w.masterLenSamples;
    if (w.masterLenSamples === 0) {
      if (lp.shiftHeldDuringTake) {
        for (let src = 0; src < w.looperCount; src++) {
          if (src === looper) continue;
          const o = w.loopers[src];
          if (o.hasContent && o.playing) { o.playing = false; o.ps_play = 0; }
        }
      }
      let lenSamples = snapshotWriteIdx(w, looper);
      if (lenSamples < kShortestFirstLoopSeconds * SIM_SAMPLE_RATE) {
        abandonTake(w, lp);
        return;
      }
      lenSamples = Math.min(lenSamples, SIM_LONGEST_LOOP);
      w.masterLenSamples = lenSamples;
      w.masterLooper = looper;
      w.masterArmMs = (lp.recordStartT / SIM_SAMPLE_RATE) * 1000;
      const recordedSeconds = w.masterLenSamples / SIM_SAMPLE_RATE;
      const linkSnap = linkAudioRead(w);
      const adoptLinkTempo = w.legacyAdoptLinkTempo === true
        && linkSnap.synced && linkSnap.bpm > 1.0;
      const legacyPeerGate = w.legacyPeerGate === true
        && countOtherConnectedFromSession(w.link.session) > 0;
      let solvedBpm;
      let solvedBeats;
      if (legacyPeerGate) {
        solvedBpm = linkSnap.bpm;
        solvedBeats = Math.max(1, Math.floor((recordedSeconds * linkSnap.bpm) / 60.0 + 0.5));
      } else if (adoptLinkTempo) {
        solvedBpm = linkSnap.bpm;
        solvedBeats = snapBeatsToPow2((recordedSeconds * linkSnap.bpm) / 60.0);
      } else {
        const solved = deriveTempoQuant(recordedSeconds, 120.0, !w.quantAllBeats);
        solvedBpm = solved.bpm;
        solvedBeats = solved.beats;
      }
      if (adoptLinkTempo || legacyPeerGate) {
        const beatSamples = (60.0 / solvedBpm) * SIM_SAMPLE_RATE;
        w.masterLenSamples = Math.max(1, Math.min(Math.round(solvedBeats * beatSamples), SIM_LONGEST_LOOP));
      }
      w.bridgeStaleQuantum = LINK_QUANTUM;
      if (w.deferBeatsWrite) {
        w.pendingBeats = { bpm: solvedBpm, beats: solvedBeats, atT: w.t + 1 };
      } else {
        w.recordedBpm = solvedBpm;
        w.recordedBeats = solvedBeats;
      }
      if (!adoptLinkTempo && !legacyPeerGate) {
        w.link.local.imposeTempo(solvedBpm, timeMs);
        refreshLinkSnapshot(w);
      }
      lp.ps_finishtarget = w.masterLenSamples;
      lp.ps_finishreq = 1;
      lp.ps_rec = 0;
      lp.finishReqReleaseAtT = w.t + msToSimSamples(50);
      lp.finishTargetPending = w.masterLenSamples;
      lp.finishPendingSinceT = w.t;
      lp.pauseOthersOnFinish = false;
    } else {
      const rawSamples = snapshotWriteIdx(w, looper);
      if (rawSamples <= 0) {
        abandonTake(w, lp);
        return;
      }
      let tempoScale = 1.0;
      const linkSnap = linkAudioRead(w);
      if (linkSnap.synced) {
        const recordedBpm = w.recordedBpm;
        const curBpm = linkSnap.bpm;
        if (recordedBpm > 1.0 && curBpm > 1.0) tempoScale = recordedBpm / curBpm;
      }
      const effectiveSamples = w.tempoScaleInverted ? rawSamples * tempoScale : rawSamples / tempoScale;
      const beatsPerMasterLen = Math.max(1.0, w.recordedBeats);
      const oneBeat = Math.max(1.0, w.masterLenSamples / beatsPerMasterLen);
      const takeLenBeats = effectiveSamples / oneBeat;
      const phraseBeats = Math.max(1.0, beatsPerMasterLen);
      const legacy = w.legacyFinishAnchor === true;
      let anchorGridBeats = legacy ? pickAnchorGridBeats(takeLenBeats) : ladderAnchorBeats(phraseBeats, takeLenBeats);
      if (!legacy && anchorGridBeats > phraseBeats) anchorGridBeats = phraseBeats;
      const pastMultiple = Math.floor(takeLenBeats / anchorGridBeats + 0.0001);
      const pastNodeBeats = pastMultiple * anchorGridBeats;
      const futureNodeBeats = pastNodeBeats + anchorGridBeats;
      const overshootBeats = takeLenBeats - pastNodeBeats;
      const cutToleranceBeats = legacy ? 1.0 : NEAR_CUT_BEATS;
      let finalBeats = (!legacy && Math.abs(takeLenBeats - 1) <= WHOLE_BEAT_SNAP_BEATS)
        ? 1
        : ((pastMultiple >= 1 && overshootBeats <= cutToleranceBeats + 0.0001)
          ? pastNodeBeats
          : futureNodeBeats);
      if (!legacy && takeLenBeats < 2 * phraseBeats && finalBeats > phraseBeats) finalBeats = phraseBeats;
      if (!legacy && !w.quantAllBeats) finalBeats = nearestExponentQuantBeats(takeLenBeats);
      const beatLenSamplesNow = w.tempoScaleInverted ? oneBeat / tempoScale : oneBeat * tempoScale;
      if (!legacy) finalBeats = beatsThatFitALoop(finalBeats, beatLenSamplesNow, anchorGridBeats, !w.quantAllBeats);
      const quantized = Math.min(Math.max(finalBeats * beatLenSamplesNow, 1), SIM_LONGEST_LOOP);
      lp.ps_finishtarget = quantized;
      lp.ps_finishreq = 1;
      lp.ps_rec = 0;
      lp.finishReqReleaseAtT = w.t + msToSimSamples(50);
      lp.finishTargetPending = quantized;
      lp.finishPendingSinceT = w.t;
      lp.pauseOthersOnFinish = lp.shiftHeldDuringTake;
    }
  } else if (!lp.hasContent) {
    adoptPeerGrid(w);
    lp.ps_rec = 1;
    lp.recording = true;
    lp.recordStartT = w.t;
    lp.shiftHeldDuringTake = w.shiftHeld;
  } else if (lp.playing) {
    lp.ps_play = 0;
    lp.playing = false;
  } else {
    lp.ps_play = 1;
    lp.playing = true;
  }
  publishTransport(w);
}

function publishTransport(w) {
  let anyPlaying = false;
  for (const lp of w.loopers) if (lp.playing) { anyPlaying = true; break; }
  if (w.lastPublishedPlaying === anyPlaying) return;
  w.lastPublishedPlaying = anyPlaying;
  if (!anyPlaying) {
    if (!w.weStartedTransport) return;
    w.weStartedTransport = false;
  } else {
    w.weStartedTransport = true;
  }
  const timeMs = (w.t / SIM_SAMPLE_RATE) * 1000;
  w.link.local.setTransportPlaying(anyPlaying, timeMs);
  refreshLinkSnapshot(w);
}

function onPadPress(w, looper) {
  const lp = w.loopers[looper];
  const alreadyHeld = lp.held;
  lp.held = true;
  if (alreadyHeld) return;
  lp.erased = false;
  lp.holdStartT = w.t;
  if (!lp.hasContent || lp.recording) {
    applyRecPlayCycle(w, looper);
    lp.armedOnPress = true;
  } else {
    lp.armedOnPress = false;
  }
}

function onPadRelease(w, looper) {
  const lp = w.loopers[looper];
  if (lp.armedOnPress) {
    lp.armedOnPress = false;
    lp.held = false;
    return;
  }
  if (lp.held && !lp.erased) {
    applyRecPlayCycle(w, looper);
  }
  lp.held = false;
}

function resetParamDefaults(w) {
  for (const k of Object.keys(PARAM_DEFAULTS)) w.params[k] = PARAM_DEFAULTS[k];
}

function onClearAll(w, held, resetDefaults = true) {
  if (held && resetDefaults) resetParamDefaults(w);
  w.ps_clearall = held ? 1 : 0;
  if (!held) return;
  for (let i = 0; i < w.looperCount; i++) {
    const lp = w.loopers[i];
    const wasRecording = lp.recording;
    lp.held = false; lp.erased = false; lp.armedOnPress = false; lp.playing = false;
    lp.hasContent = false; lp.wrapLenStaleAfterWipe = true; lp.recording = false;
    lp.armBeatAbs = null;
    lp.ps_play = 0; lp.ps_rec = 0;
    if (wasRecording) {
      lp.ps_finishtarget = snapshotWriteIdx(w, i);
      lp.ps_finishreq = 1;
      lp.finishReqReleaseAtT = w.t + msToSimSamples(50);
    } else {
      lp.ps_finishreq = 0;
      lp.finishReqReleaseAtT = 0;
    }
    lp.finishTargetPending = 0; lp.pauseOthersOnFinish = false;
  }
  w.masterLenSamples = 0;
  w.masterLooper = -1;
  w.borrowedGrid = false;
  w.recordedBpm = 0;
  w.recordedBeats = 0;
  w.link.local.resetTempoAuthority();
  publishTransport(w);
}

function onShiftPress(w) { w.shiftHeld = true; }
function onShiftRelease(w) { w.shiftHeld = false; }

function onHoldEraseTick(w, looper) {
  const lp = w.loopers[looper];
  if (!lp.held || lp.erased) return;
  if (w.t - lp.holdStartT < kHoldEraseSamples) return;
  lp.ps_erase = 1;
  lp.eraseReleaseAtT = w.t + msToSimSamples(50);
  if (lp.recording) {
    lp.ps_rec = 0;
    lp.ps_finishtarget = snapshotWriteIdx(w, looper);
    lp.ps_finishreq = 1;
    lp.finishReqReleaseAtT = w.t + msToSimSamples(50);
    lp.recording = false;
  }
  lp.finishTargetPending = 0;
  lp.pauseOthersOnFinish = false;
  lp.erased = true;
  lp.armedOnPress = false;
  lp.armBeatAbs = null;
  lp.hasContent = false;
  lp.wrapLenStaleAfterWipe = true;
  lp.playing = false;
  lp.ps_play = 0;
}

function pollHoldsTick(w) {
  for (let i = 0; i < w.looperCount; i++) {
    const lp = w.loopers[i];
    if (lp.recording && lp.finishTargetPending <= 0 && lp.dsp.gate > 0.5 && snapshotWriteIdx(w, i) >= SIM_LONGEST_LOOP) applyRecPlayCycle(w, i);
    if (lp.finishTargetPending <= 0) continue;
    const reached = snapshotWriteIdx(w, i) >= lp.finishTargetPending;
    if (reached) {
      lp.recording = false;
      lp.finishTargetPending = 0;
      if (lp.pauseOthersOnFinish) {
        lp.pauseOthersOnFinish = false;
        for (let src = 0; src < w.looperCount; src++) {
          if (src === i) continue;
          const o = w.loopers[src];
          if (o.hasContent && o.playing) { o.playing = false; o.ps_play = 0; }
        }
      }
    }
  }
  if (w.shiftHeld) {
    for (const lp of w.loopers) if (lp.recording) lp.shiftHeldDuringTake = true;
  }
  for (const lp of w.loopers) {
    if (lp.eraseReleaseAtT !== 0 && w.t >= lp.eraseReleaseAtT) {
      lp.ps_erase = 0;
      lp.eraseReleaseAtT = 0;
    }
    if (lp.finishReqReleaseAtT !== 0 && w.t >= lp.finishReqReleaseAtT) {
      lp.ps_finishreq = 0;
      lp.finishReqReleaseAtT = 0;
    }
  }
  for (let i = 0; i < w.looperCount; i++) onHoldEraseTick(w, i);

  let anyHasContent = false;
  for (const lp of w.loopers) if (lp.hasContent) { anyHasContent = true; break; }
  if (!anyHasContent) {
    for (let i = 0; i < w.looperCount; i++) {
      const lp = w.loopers[i];
      if (!lp.wrapLenStaleAfterWipe && snapshotWrapLen(w, i) > 1) {
        lp.hasContent = true;
        anyHasContent = true;
      }
    }
  }
  const waitingOnAPeerGrid = w.borrowedGrid && w.loopers.some((lp) => lp.recording);
  if (!anyHasContent && w.masterLenSamples !== 0 && !waitingOnAPeerGrid) {
    w.masterLenSamples = 0;
    w.masterLooper = -1;
    w.borrowedGrid = false;
    w.recordedBpm = 0;
    w.recordedBeats = 0;
    w.link.local.resetTempoAuthority();
  }
}

function stepOneSample(w) {
  wakeControlForImpose(w);
  if (w.pendingBeats && w.t >= w.pendingBeats.atT) {
    w.recordedBpm = w.pendingBeats.bpm;
    w.recordedBeats = w.pendingBeats.beats;
    w.pendingBeats = null;
  }
  if (w.t % kControlTickSamples === 0) {
    w.bridgeStaleQuantum = 0;
    tellGrid(w);
    applyPendingPhaseImpose(w.link.session);
    if (w.resnapAfterRebase && w.seenRebaseSeq !== w.link.session.rebaseSeq) {
      w.seenRebaseSeq = w.link.session.rebaseSeq;
      w.creationSnapPending = true;
    }
    refreshLinkSnapshot(w);
  }
  const masterPhasePrev = w.masterPhaseSamples;

  const s = w.linkSnapHeld;
  const linkDriving = !!(s && s.synced && s.bpm > 1.0);
  const linkVarispeedEngaged = linkDriving && w.recordedBpm > 1.0;
  let linkSpeedRatio = 1.0;
  if (linkVarispeedEngaged) linkSpeedRatio = s.bpm / w.recordedBpm;
  const anchorRate = w.varispeedOnAnchor ? linkSpeedRatio : 1.0;
  const manualPunchActive = Math.abs(w.manualSpeedMul - 1.0) > 0.3;
  if (!linkVarispeedEngaged || manualPunchActive) w.linkPhaseTrim = 0.0;

  const effSpeed = w.manualSpeedMul * linkSpeedRatio;
  const masterLen = w.masterLenSamples;
  const masterJustCreated = w.prevMasterLen <= 0 && masterLen > 0;
  w.prevMasterLen = masterLen;
  if (masterJustCreated && !w.borrowedGrid) {
    const loopMs = (masterLen / SIM_SAMPLE_RATE) * 1000;
    imposePhase(w, 0.0, w.masterArmMs - loopMs);
    w.awaitingImposeRebase = true;
    w.imposeRebaseSeqAtRequest = (s && s.rebaseSeq) || 0;
    const sincePress = w.t - Math.round((w.masterArmMs / 1000) * SIM_SAMPLE_RATE);
    w.masterPhaseSamples = ((sincePress % masterLen) + masterLen) % masterLen - (linkDriving ? anchorRate : linkSpeedRatio);
  }

  if (masterLen > 0) {
    if (linkDriving) {
      const curBpm = s.bpm;
      const bpmChanged = w.lastLinkBpmSeen > 0 && Math.abs(curBpm - w.lastLinkBpmSeen) > 0.05;
      w.lastLinkBpmSeen = curBpm;
      w.tempoStableSamples = bpmChanged ? 0 : w.tempoStableSamples + 1;

      if (w.awaitingImposeRebase && (s.rebaseSeq || 0) !== w.imposeRebaseSeqAtRequest) w.awaitingImposeRebase = false;
      const target = w.awaitingImposeRebase ? null : linkTargetSamplesAt(w, (w.t / SIM_SAMPLE_RATE) * 1e6);
      let anyAudible = false;
      for (const lp of w.loopers) if (lp.playing || lp.recording) { anyAudible = true; break; }

      if (masterJustCreated && target !== null) w.lastLinkPhaseMicroBeats = -1;

      const fresh = target !== null && s.beatPhaseMicroBeats !== w.lastLinkPhaseMicroBeats;
      if (fresh) w.lastLinkPhaseMicroBeats = s.beatPhaseMicroBeats;

      if (masterJustCreated) w.wasLinkSynced = true;
      const linkJoined = linkDriving && !w.wasLinkSynced;
      let joinErrBeats = 0.0;
      if (linkJoined && target !== null) {
        w.wasLinkSynced = true;
        const half = masterLen * 0.5;
        const raw = (target - w.masterPhaseSamples + half) % masterLen;
        const delta = ((raw < 0 ? raw + masterLen : raw)) - half;
        joinErrBeats = Math.abs(delta) / (masterLen / Math.max(1.0, w.recordedBeats));
        if (!masterJustCreated && w.joinSnapEnabled && joinErrBeats > kJoinSnapErrBeats) {
          const beatNow = w.masterPhaseSamples / (masterLen / Math.max(1.0, w.recordedBeats));
          imposePhase(w, beatNow, (w.t / SIM_SAMPLE_RATE) * 1000);
        }
      }

      const adoptSnap = masterJustCreated && w.borrowedGrid;
      if (adoptSnap && target === null) w.creationSnapPending = true;
      const snapNow = w.phaseLockEnabled && target !== null
          && (!masterJustCreated || adoptSnap) && (!anyAudible || w.creationSnapPending || adoptSnap);
      if (snapNow) {
        w.masterPhaseSamples = target;
        w.linkPhaseTrim = 0.0;
        w.tempoStableSamples = 0;
        w.creationSnapPending = false;
        w.linkPhaseErrBeats = 0.0;
      } else {
        w.masterPhaseSamples += anchorRate + (w.phaseLockEnabled ? w.linkPhaseTrim : 0.0);
        if (fresh && target !== null) {
          const half = masterLen * 0.5;
          const raw = (target - w.masterPhaseSamples + half) % masterLen;
          const delta = ((raw < 0 ? raw + masterLen : raw)) - half;
          const oneBeat = masterLen / Math.max(1.0, w.recordedBeats);
          w.linkPhaseErrBeats = delta / oneBeat;
          const tempoStable = w.tempoStableSamples >= SIM_SAMPLE_RATE;
          if (tempoStable && linkVarispeedEngaged && !manualPunchActive) {
            let trim = delta * kLinkPhaseTrimPerSample;
            if (trim > kLinkPhaseTrimMax) trim = kLinkPhaseTrimMax;
            if (trim < -kLinkPhaseTrimMax) trim = -kLinkPhaseTrimMax;
            w.linkPhaseTrim = trim;
          } else {
            w.linkPhaseTrim = 0.0;
          }
        }
      }
    } else {
      w.masterPhaseSamples += linkSpeedRatio + w.linkPhaseTrim;
      w.creationSnapPending = false;
      if (w.resnapOnReconnect) w.wasLinkSynced = false;
      w.lastLinkBpmSeen = 0.0;
      w.tempoStableSamples = 0;
      w.lastLinkPhaseMicroBeats = -1;
      w.linkPhaseTrim = 0.0;
      w.linkPhaseErrBeats = 0.0;
    }
    w.masterPhaseSamples = ((w.masterPhaseSamples % masterLen) + masterLen) % masterLen;
  } else {
    w.masterPhaseSamples = 0;
    w.linkPhaseErrBeats = 0.0;
    w.creationSnapPending = false;
    if (w.resnapOnReconnect) w.wasLinkSynced = false;
  }
  const firstTake = w.masterLooper >= 0 && w.loopers[w.masterLooper] ? w.loopers[w.masterLooper].dsp : null;
  const firstTakeAge = firstTake && firstTake.gate > 0.5 && firstTake.armedOnGrid !== w.masterLenSamples ? firstTake.widx + 1 : -1;
  const results = [];
  for (let i = 0; i < w.looperCount; i++) {
    const lp = w.loopers[i];
    const inp = {
      recN: lp.ps_rec, finishReqN: lp.ps_finishreq, finishTargetN: lp.ps_finishtarget,
      eraseN: lp.ps_erase, clearAll: w.ps_clearall,
      masterPhase: w.masterPhaseSamples, masterPhasePrev, masterLen: w.masterLenSamples,
      recordedBeats: w.recordedBeats,
      effSpeed, manualSpeed: w.manualSpeedMul, latencyBiasN: lp.ps_latencybias, firstTakeAge,
      resyncCoeff: kResyncCoeffPerSample, legacyBake: w.legacyBakeVarispeed === true,
      legacyPunchAtTakeEnd: w.legacyPunchAtTakeEnd === true,
      legacyLinkVarispeed: w.legacyLinkVarispeed === true,
      inputSample: w.inputImpulse && w.inputImpulse.at === w.t ? w.inputImpulse.amp : 0,
    };
    const next = stepSample(lp.dsp, inp);
    lp.dsp = next;
    if (next.armEdge) lp.armBeatAbs = armOriginBeatAbs(w, next.rsm);
    results.push(next);
  }
  w.t += 1;
  pollHoldsTick(w);
  return results;
}

function advance(w, samples) {
  for (let i = 0; i < samples; i++) stepOneSample(w);
}

function circularGap(a, b, period) {
  let d = (a - b) % period;
  if (d < 0) d += period;
  return Math.min(d, period - d);
}

function advancePair(a, b, samples) {
  for (let i = 0; i < samples; i++) { stepOneSample(a); stepOneSample(b); }
}

function makePair(bpm) {
  const session = createLinkSession(bpm);
  const peerA = createLinkPeer('A', session);
  const peerB = createLinkPeer('B', session);
  registerPeer(peerA);
  registerPeer(peerB);
  const a = createWorld({ looperCount: 4, initialLinkBpm: bpm });
  const b = createWorld({ looperCount: 4, initialLinkBpm: bpm });
  a.link = { session, local: peerA, remote: peerB };
  b.link = { session, local: peerB, remote: peerA };
  return { session, peerA, peerB, a, b };
}

module.exports = {
  circularGap, advancePair, makePair,
  createWorld, advance, stepOneSample, PARAM_DEFAULTS, resetParamDefaults,
  onPadPress, onPadRelease, onClearAll, onShiftPress, onShiftRelease,
  msToSimSamples, SIM_SAMPLE_RATE, SIM_MAXLEN, SIM_LONGEST_LOOP,
  snapshotWriteIdx, snapshotWrapLen, linkAudioRead, deriveTempoQuant, snapBeatsToPow2,
  nearestExponentQuantBeats, kExponentQuantBeats, toggleQuantAllBeats,
  effSpeedNow, beatsFoldBasis, refreshLinkSnapshot, linkTargetSamplesAt,
};
