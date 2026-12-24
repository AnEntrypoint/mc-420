#!/usr/bin/env node
const fs = require('fs');
const path = require('path');
const { BorrowedRig, status, sleep, SYNTH_BUTTON, INPUT_PADS, CLOCK_PLAYER_INPUT, QUARTER_LEVEL, START_STOP_PAD } = require('./borrowed-rig.cjs');
const { record } = require('./scarlett-capture.cjs');

const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
  const [k, v] = a.replace(/^--/, '').split('=');
  return [k, v === undefined ? '1' : v];
}));
if (!opts.out) {
  console.error('usage: node tools/audio/ko-start-take.cjs --out=<dir> [--rounds=6] [--first=0] [--quiet] [--host=192.168.137.132]');
  process.exit(2);
}
const host = opts.host || '192.168.137.132';
const out = path.resolve(opts.out);
const first = Number(opts.first || 0);
const rounds = Number(opts.rounds || 6);
const LOOP_BEATS = 8;
const TEMPOS = [118, 104, 131];
const BLIP_NOTE = 97;
const PASSES_HEARD = 3.2;

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const events = fs.openSync(path.join(out, 'events.jsonl'), 'w');
  const mark = (tag, extra) => fs.writeSync(events, JSON.stringify({ t: Date.now(), tag, ...extra }) + '\n');
  const rig = await BorrowedRig.open({ host, journal: path.join(out, 'journal.jsonl'), onHands: (n) => { mark('hands', { n }); console.log('SOMEBODY PLAYS (' + n + ')'); } });
  const capture = record(out, opts.target);
  rig.startedProcess(capture.pid);
  const clock = async () => { const s = await status(host); return s && { clock: s.midi_clock, bpm: s.link && s.link.bpm, beats: s.recorded_beats, length: s.loopers.wraplen[0], xruns: s.xruns, gaps: s.round_trip_hold.silent_gaps }; };
  const standStill = async () => {
    const plays = async () => ((await status(host)) || {}).midi_clock?.plays;
    if (!(await plays().catch(() => false))) return;
    await rig.press(START_STOP_PAD);
    for (const end = Date.now() + 3000; Date.now() < end && (await plays()); await sleep(100)) {}
    await sleep(500);
  };
  let failure = null;
  try {
    for (const pad of INPUT_PADS) { await rig.press(pad); await sleep(300); }
    if (!rig.latest.synth.engaged) { await rig.shifted(SYNTH_BUTTON); await sleep(1200); }
    await rig.pluckSynth();
    if (opts.quiet) mark('quiet', { levels: await rig.turnInputLevel(CLOCK_PLAYER_INPUT, QUARTER_LEVEL) });
    mark('before', { s: await clock() });
    for (let n = first; n < first + rounds; n++) {
      const beatMs = 60000 / TEMPOS[n % TEMPOS.length];
      await rig.startLoop(0);
      const armed = performance.now();
      await sleep(beatMs * 1.5);
      rig.send([0x91, BLIP_NOTE, 50]);
      await sleep(40);
      rig.send([0x81, BLIP_NOTE, 0]);
      await sleep(Math.max(0, armed + LOOP_BEATS * beatMs - 60 - performance.now()));
      mark('finish', { round: n });
      await rig.finishLoop(0);
      await sleep(LOOP_BEATS * beatMs * PASSES_HEARD);
      const s = await clock();
      mark('played', { round: n, s });
      console.log(n, JSON.stringify(s));
      await rig.clearOwn();
      await sleep(1500);
    }
  } catch (e) { failure = e; }
  await capture.stop({ host, mode: 'ko-start' });
  await standStill();
  if (failure) console.log('STOPPED: ' + failure.message);
  const unlike = await rig.giveBack();
  console.log('SESSION_DONE ' + out);
  process.exit(failure || unlike ? 1 : 0);
})().catch((e) => { console.error('SESSION_FAIL ' + e.message); process.exit(e.exitCode || 1); });
