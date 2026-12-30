#!/usr/bin/env node
'use strict';
const fs = require('fs');
const path = require('path');
const { BorrowedRig, status, sleep, SYNTH_BUTTON, INPUT_PADS, PSYDUB_DEEP_REST } = require('./borrowed-rig.cjs');
const { record, digitalMaster } = require('./scarlett-capture.cjs');

const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
  const [k, v] = a.replace(/^--/, '').split('=');
  return [k, v === undefined ? '1' : v];
}));
if (!opts.out || !['dials', 'undo'].includes(opts.mode)) {
  console.error('usage: node tools/audio/loops-take.cjs --mode=dials|undo --out=<dir> [--host=192.168.137.132] [--level=20]');
  process.exit(2);
}
const host = opts.host || '192.168.137.132';
const out = path.resolve(opts.out);
const LEVEL = Number(opts.level || 16);
const LOUDEST_MASTER = 0.3;
const LONG_MS = 4000;
const SHORT_MS = 1000;
const ARM_EARLY_MS = 100;
const LOOPS = 20;
const LOWEST_NOTE = 60;
const NOTES_APART = 2;
const SLOT_MS = 50;
const SLOT_OF_LOOP = [17, 5, 10, 15, 1, 6, 11, 16, 2, 7, 12, 18, 4, 9, 14, 19, 3, 8, 13, 0];
const FIRST_SLOT_MS = 100;
const HELD_MS = 250;
const LISTEN_PASSES = 4;
const HAND_RESTS_MS = 700;
const TOUCH_AT = 0.88, FAR_FROM = 0.42, FAR_TO = 0.82, LET_GO_AT = 1.86;
const HAND_MOVES_EVERY_MS = 60;
const PLUCK_KEEPS = 0.4;
const NEAR_A_SINE = { CONTOUR: 0, SPACE: 0, CUTOFF: 0.25 };
const LEVEL_DIAL = 0;
const LOOP_STANDS_AT = 52;
const LOOP_STANDS_AT_FOR_THE_SCARLETT = 30;
const DIALS = {
  FILTER: { dial: 1, rest: 64, far: 0, moves: true },
  DELAY: { dial: 2, rest: 0, far: 100 },
  REVERB: { dial: 3, rest: 0, far: 110 },
  PITCH: { dial: 4, rest: 64, far: 127, moves: true },
  DECAY: { dial: 5, rest: 127, far: 13, moves: true },
  DRIVE: { dial: 6, rest: 0, far: 127, moves: true },
  START: { dial: 7, rest: 0, far: 32, moves: true },
};

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const rig = await BorrowedRig.open({ host, journal: path.join(out, 'journal.jsonl'), onHands: (n) => console.log('SOMEBODY PLAYS (' + n + ')') });
  const digital = opts.source === 'scarlett' || opts.target ? null : digitalMaster();
  if (opts.source === 'digital' && !digital) throw new Error('the digital master does not reach this computer');
  const target = opts.target || digital || undefined;
  const capture = record(out, target);
  rig.startedProcess(capture.pid);
  const plan = { mode: opts.mode, loops: [], stages: [] };
  let period = LONG_MS;
  let origin = 0;
  const now = () => performance.timeOrigin + performance.now();
  let loudest = 0;
  const until = async (at) => {
    loudest = Math.max(loudest, (rig.latest.audio_peak && rig.latest.audio_peak.master) || 0);
    if (rig.latest.audio_peak && rig.latest.audio_peak.master >= LOUDEST_MASTER) throw new Error('the output reached ' + rig.latest.audio_peak.master);
    await sleep(Math.max(0, at - now()));
  };
  const nextPass = (place, least = 0) => origin + (Math.ceil((now() + least - origin) / period - place) + place) * period;
  const note = async (n, heldMs) => { rig.send([0x91, n, LEVEL]); await sleep(heldMs); rig.send([0x81, n, 0]); };
  const first = async (loop, lengthMs, notes) => {
    await rig.startLoop(loop);
    origin = now();
    const playing = Promise.all(notes.map(async ({ note: n, at }) => { await until(origin + at); await note(n, HELD_MS); }));
    await until(origin + lengthMs);
    await rig.finishLoop(loop);
    await playing;
    await sleep(500);
    const s = await status(host);
    plan.loops.push({ loop, lengthMs: s.loopers.wraplen[loop] / 48, notes });
    period = Math.round(LONG_MS / lengthMs) * s.loopers.wraplen[loop] / 48;
    plan.periodMs = period;
  };
  const take = async (loop, notes) => {
    const from = nextPass(0, ARM_EARLY_MS + 50);
    const playing = Promise.all(notes.map(async ({ note: n, at }) => { await until(from + at); await note(n, HELD_MS); }));
    await until(from - ARM_EARLY_MS);
    await rig.startLoop(loop);
    await until(from + period - 2 * ARM_EARLY_MS);
    await rig.finishLoop(loop);
    await playing;
    await until(from + period + ARM_EARLY_MS);
    plan.loops.push({ loop, lengthMs: period, notes });
  };
  const listen = async (name, extra = {}, passes = LISTEN_PASSES) => {
    console.log('loudest master so far', loudest.toFixed(3));
    await until(nextPass(0, 200));
    const from = now();
    await until(from + passes * period + 300);
    const s = await status(host);
    plan.stages.push({ name, from, passes, xruns: s.xruns, gaps: s.round_trip_hold.silent_gaps, late: s.synth.late, content: s.loopers.content, core: s.core_busy, ...extra });
    console.log(name, JSON.stringify(plan.stages[plan.stages.length - 1]));
  };

  const standsAt = Number(opts.stands || (/aloop_looper/.test(target || '') ? LOOP_STANDS_AT : LOOP_STANDS_AT_FOR_THE_SCARLETT));
  const turnDown = (loop) => rig.setLoops([loop], LEVEL_DIAL, standsAt);
  const dials = async () => {
    const notesOf = (loop) => [0, LONG_MS / 2].map((half) => ({ note: LOWEST_NOTE + loop * NOTES_APART, at: half + FIRST_SLOT_MS + SLOT_OF_LOOP[loop] * SLOT_MS }));
    await first(0, LONG_MS, notesOf(0));
    await turnDown(0);
    for (let loop = 1; loop < LOOPS; loop++) { await take(loop, notesOf(loop)); await turnDown(loop); }
    await listen('rest');
    const names = Object.keys(DIALS);
    const groupsOf = (list) => list.map((name, n) => ({ name, ...DIALS[name], loops: Array.from({ length: LOOPS }, (_, l) => l).filter((l) => l % list.length === n) }));
    const every = groupsOf(names);
    for (const g of every) { await rig.setLoops(g.loops, g.dial, g.far); await sleep(HAND_RESTS_MS); }
    await sleep(1500);
    await listen('whole loop', { groups: every });
    for (const g of every) { await rig.setLoops(g.loops, g.dial, g.rest); await sleep(HAND_RESTS_MS); }
    await sleep(6000);
    await listen('back at rest', { groups: every });
    const moving = groupsOf(names.filter((name) => DIALS[name].moves));
    for (const g of moving) {
      await until(nextPass(TOUCH_AT, 100) - g.loops.length * 20);
      const pass = nextPass(0, 100);
      const inwards = g.rest > 0 ? -1 : 1, outwards = g.far > g.rest ? -1 : 1;
      await rig.holdLoops(g.loops, async (turn) => {
        for (const value of [1, 0]) turn(g.dial, value);
        for (let k = 0; now() < pass + (LET_GO_AT - 1) * period; k++) {
          const place = (now() - pass) / period;
          const isFar = place > FAR_FROM && place < FAR_TO;
          turn(g.dial, Math.min(127, Math.max(0, isFar ? g.far + (k % 2) * outwards : g.rest + (k % 2) * (g.rest === 64 ? 1 : inwards))));
          await sleep(HAND_MOVES_EVERY_MS);
        }
      });
      await sleep(HAND_RESTS_MS);
    }
    await sleep(period);
    await listen('moves', { groups: moving }, 6);
    await sleep(2 * period);
    await listen('moves later', { groups: moving }, 6);
  };

  const undo = async () => {
    await first(0, SHORT_MS, [{ note: 50, at: 80 }]);
    await take(1, [{ note: 63, at: 350 }, { note: 70, at: 1850 }, { note: 77, at: 2600 }]);
    for (const [round, { top, awayMs }] of [{ top: false, awayMs: 3700 }, { top: false, awayMs: 9300 }, { top: true, awayMs: 5400 }, { top: true, awayMs: 10900 }].entries()) {
      if (top) { await until(nextPass(0.31 + round * 0.13)); await rig.fromTheTop(); await sleep(1500); }
      await listen('before erase ' + round, { round, top, part: 'before' }, 3);
      plan.stages[plan.stages.length - 1].erasedAt = now();
      await rig.eraseLoop(1);
      await sleep(awayMs / 2);
      const s = await status(host);
      plan.stages.push({ name: 'gone ' + round, round, top, part: 'gone', from: now() - 1000, passes: 0, content: s.loopers.content });
      await sleep(awayMs / 2);
      const undoneAt = now();
      await rig.undo();
      await sleep(800);
      await listen('after undo ' + round, { round, top, part: 'after', undoneAt }, 3);
    }
  };

  const lostBlocks = async () => (await status(host)).audio_device.mirror_lost_blocks || 0;
  const lostBefore = await lostBlocks();
  let failure = null;
  try {
    for (const pad of INPUT_PADS) { await rig.press(pad); await sleep(300); }
    if (!rig.latest.synth.engaged) { await rig.shifted(SYNTH_BUTTON); await sleep(1200); }
    if (opts.mode === 'dials') await rig.chooseShelfSound(PSYDUB_DEEP_REST);
    await rig.turnSynth(opts.mode === 'dials' ? NEAR_A_SINE : { CONTOUR: PLUCK_KEEPS, SPACE: 0, CUTOFF: 0.5 });
    await sleep(500);
    await (opts.mode === 'dials' ? dials : undo)();
  } catch (e) { failure = e; }
  if (failure === null) { plan.clearedAt = now(); await rig.clearOwn(); await sleep(1500); plan.contentAfterClear = (await status(host)).loopers.content; }
  plan.lostByTheMirror = /aloop_looper/.test(target || '') ? await lostBlocks() - lostBefore : 0;
  await capture.stop({ host, mode: opts.mode });
  fs.writeFileSync(path.join(out, 'plan.json'), JSON.stringify(plan, null, 1) + '\n');
  if (failure) console.log('STOPPED: ' + failure.message);
  const unlike = await rig.giveBack();
  console.log('SESSION_DONE ' + out);
  process.exit(failure || unlike ? 1 : 0);
})().catch((e) => { console.error('SESSION_FAIL ' + e.message); process.exit(e.exitCode || 1); });
