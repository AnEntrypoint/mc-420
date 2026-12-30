'use strict';
const fs = require('fs');
const path = require('path');
const { noteHz, samplesInTake, clickAt, sharpestBend, cutAt, CUT_DROP_DB } = require('./bench-sound.cjs');

const WINDOW_MS = 80;
const BELL = Array.from({ length: WINDOW_MS }, (_, w) => (1 - Math.cos(2 * Math.PI * (w + 0.5) / WINDOW_MS)) / WINDOW_MS);
const LAG_REACH_MS = 80;
const NOBODY_PLAYS_FROM_MS = 1420, NOBODY_PLAYS_TO_MS = 1720;
const AS_BEFORE_DB = 1.5;
const EVERY_PASS_ALIKE_DB = 1;
const SAME_PLACE_MS = 3;
const START_WITHIN_MS = 20;
const ALIVE_OVER_FLOOR_DB = 20;
const A_CLICK_IS_LOUDER_BY_DB = 3;
const TINY = 1e-9;
const HARMONIC_OVER_NOISE_DB = 5;
const A_LEVEL_HOLDS_OVER_NOISE_DB = 25;
const A_TAIL_IS_HEARD_OVER_A_FLOOR_DB = 60;
const SOME_TAIL_DB = 3;
const TOO_NOISY = 'the recording is too noisy to judge';
const AN_UNDO_IS_HEARD_FROM_MS = -100, AN_UNDO_IS_HEARD_TO_MS = 900;
const db = (x) => 20 * Math.log10(Math.max(x, TINY));
const mean = (list) => list.reduce((a, b) => a + b, 0) / list.length;
const round = (v, digits = 1) => Number(v.toFixed(digits));

const TAIL_UNDER_ITS_STROKE_DB = 66;
const soundsOn = (now, rest) => Math.min(now.gap - rest.gap, now.gap - now.tone + TAIL_UNDER_ITS_STROKE_DB);

const HEARD = {
  FILTER: { what: 'its tone is quieter, dB', of: (now, rest) => now.tone - rest.tone, good: (v) => v <= -6 },
  DELAY: { what: 'it sounds on between its strokes, dB', of: soundsOn, good: (v) => v >= 6 },
  REVERB: { what: 'it sounds on between its strokes, dB', of: soundsOn, good: (v) => v >= 6 },
  PITCH: { what: 'its tone went up an octave, dB', of: (now, rest) => Math.min(rest.tone - now.tone, now.octave - rest.octave + 3), good: (v) => v >= 6 },
  DECAY: { what: 'its strokes end sooner, dB', of: (now, rest) => (now.late - now.early) - (rest.late - rest.early), good: (v) => v <= -3 },
  DRIVE: { what: 'its third harmonic against its tone, dB', of: (now, rest) => (now.third - now.tone) - (rest.third - rest.tone), good: (v) => v >= 3 },
};

class Tones {
  constructor({ samples, rate, origin }) { Object.assign(this, { samples, rate, origin, kept: new Map() }); }

  envelope(hz, fromMs, toMs) {
    const key = [hz, fromMs, toMs].join();
    if (this.kept.has(key)) return this.kept.get(key);
    const perMs = this.rate / 1000, steps = Math.floor(toMs - fromMs), half = WINDOW_MS / 2;
    const begin = Math.round((fromMs - this.origin - half) * perMs), turn = 2 * Math.PI * hz / this.rate;
    const re = new Float64Array(steps + WINDOW_MS), im = new Float64Array(steps + WINDOW_MS);
    for (let ms = 0; ms < re.length; ms++) for (let i = Math.round(ms * perMs), end = Math.round((ms + 1) * perMs); i < end; i++) {
      const x = this.samples[begin + i] || 0;
      re[ms] += x * Math.cos(turn * i);
      im[ms] += x * Math.sin(turn * i);
    }
    const env = new Float64Array(steps);
    for (let k = 0; k < steps; k++) {
      let a = 0, b = 0;
      for (let w = 0; w < WINDOW_MS; w++) { a += BELL[w] * re[k + w]; b += BELL[w] * im[k + w]; }
      env[k] = 2 * Math.hypot(a, b) / perMs;
    }
    this.kept.set(key, env);
    return env;
  }
}

const lagsKnown = new WeakMap();
function lagOfStage(tones, plan, stage) {
  if (!lagsKnown.has(stage)) lagsKnown.set(stage, findLag(tones, plan, stage));
  return lagsKnown.get(stage);
}

function findLag(tones, plan, stage) {
  const { from, passes } = stage, to = from + passes * plan.periodMs;
  let best = { score: -1, lag: 0 };
  const sums = new Float64Array(2 * LAG_REACH_MS + 1);
  for (const { notes } of plan.loops) for (const { note, at } of notes) {
    const env = tones.envelope(noteHz(note), from - 200, to + 300);
    const most = Math.max(...env) || 1;
    for (let lag = -LAG_REACH_MS; lag <= LAG_REACH_MS; lag++) for (let p = 0; p < passes; p++) for (let ms = 0; ms < 250; ms += 10) sums[lag + LAG_REACH_MS] += (env[Math.round(200 + p * plan.periodMs + at + lag + ms)] || 0) / most;
  }
  sums.forEach((score, k) => { if (score > best.score) best = { score, lag: k - LAG_REACH_MS }; });
  return best.lag;
}

function strokes(tones, plan, stage, loop) {
  const lag = lagOfStage(tones, plan, stage);
  const { notes } = plan.loops.find((l) => l.loop === loop);
  const hz = noteHz(notes[0].note), to = stage.from + stage.passes * plan.periodMs;
  const envelopes = [1, 2, 3].map((times) => tones.envelope(hz * times, stage.from - 200, to + 1200));
  const level = (env, at, a, b) => { let sum = 0; for (let ms = a; ms < b; ms++) sum += env[Math.round(200 + at + ms)] || 0; return db(sum / (b - a)); };
  return Array.from({ length: stage.passes }, (_, p) => notes.map(({ at }) => {
    const here = p * plan.periodMs + at + lag;
    const nobody = p * plan.periodMs + lag + (at < plan.periodMs / 2 ? 0 : plan.periodMs / 2);
    return { tone: level(envelopes[0], here, 40, 240), octave: level(envelopes[1], here, 40, 240), third: level(envelopes[2], here, 40, 240), early: level(envelopes[0], here, 40, 90), late: level(envelopes[0], here, 180, 230), gap: level(envelopes[0], nobody, NOBODY_PLAYS_FROM_MS, NOBODY_PLAYS_TO_MS), thirdGap: level(envelopes[2], nobody, NOBODY_PLAYS_FROM_MS, NOBODY_PLAYS_TO_MS) };
  }));
}

const FEATURES = ['tone', 'octave', 'third', 'early', 'late', 'gap', 'thirdGap'];
const overPasses = (passes, stroke) => Object.fromEntries(FEATURES.map((key) => [key, mean(passes.map((p) => p[stroke][key]))]));
const spread = (passes, stroke, keys) => Math.max(...keys.map((key) => { const v = passes.map((p) => p[stroke][key]); return Math.max(...v) - Math.min(...v); }));

function startMoved(tones, plan, stage, rest, loop) {
  const { notes } = plan.loops.find((l) => l.loop === loop), hz = noteHz(notes[0].note), P = Math.round(plan.periodMs);
  const folded = (s) => {
    const env = tones.envelope(hz, s.from + lagOfStage(tones, plan, s), s.from + lagOfStage(tones, plan, s) + s.passes * plan.periodMs), sum = new Float64Array(P);
    for (let ms = 0; ms < env.length; ms++) sum[Math.floor(ms % plan.periodMs) % P] += env[ms];
    return sum;
  };
  return circularLag(folded(rest), folded(stage), P);
}

function circularLag(before, after, P) {
  const score = (lag) => { let sum = 0; for (let ms = 0; ms < P; ms += 2) sum += before[ms] * after[(ms + lag + P) % P]; return sum; };
  let best = 0, most = -1;
  const scores = [];
  for (let lag = 0; lag < P; lag++) { scores[lag] = score(lag); if (scores[lag] > most) { most = scores[lag]; best = lag; } }
  const left = scores[(best + P - 1) % P], right = scores[(best + 1) % P], bend = left - 2 * most + right;
  const fine = best + (bend < 0 ? Math.max(-0.5, Math.min(0.5, 0.5 * (left - right) / bend)) : 0);
  return fine > P / 2 ? fine - P : fine;
}

function judgeDials(dir) {
  const plan = JSON.parse(fs.readFileSync(path.join(dir, 'plan.json'), 'utf8'));
  const take = samplesInTake(dir);
  if (take.lostAudio) return { verdict: 'NOT_MEASURED', why: 'the recorder lost audio' };
  if (take.atTheCeiling) return { verdict: 'NOT_MEASURED', why: take.atTheCeiling };
  if (plan.lostByTheMirror) return { verdict: 'NOT_MEASURED', why: 'the recorder lost audio: the digital output of the MC-420 lost ' + plan.lostByTheMirror + ' blocks' };
  const tones = new Tones(take);
  const stage = (name) => plan.stages.find((s) => s.name === name);
  const rest = stage('rest'), rows = [];
  const say = (loop, dial, what, value, good) => rows.push({ loop: loop + 1, dial, what, value: round(value), good });
  const restOf = new Map(plan.loops.map(({ loop }) => [loop, strokes(tones, plan, rest, loop)]));
  const heard = (s, loop) => strokes(tones, plan, s, loop);
  const drowned = [];
  const hides = {
    DRIVE: (value, now) => now.third - now.thirdGap < HARMONIC_OVER_NOISE_DB,
    DELAY: (value, now, was) => value >= SOME_TAIL_DB && was.tone - was.gap < A_TAIL_IS_HEARD_OVER_A_FLOOR_DB,
    REVERB: (value, now, was) => value >= SOME_TAIL_DB && was.tone - was.gap < A_TAIL_IS_HEARD_OVER_A_FLOOR_DB,
  };
  const drown = (dial, loop) => drowned.push('the ' + dial.toLowerCase() + ' of loop ' + (loop + 1));
  const sayHeard = (loop, dial, what, value, good, now, was) => {
    if (!good && hides[dial] && hides[dial](value, now, was)) drown(dial, loop);
    say(loop, dial, what, value, good);
  };
  for (const { loop } of plan.loops) {
    const r = overPasses(restOf.get(loop), 0);
    if (r.tone - r.gap < ALIVE_OVER_FLOOR_DB) return { verdict: 'NOT_MEASURED', why: 'loop ' + (loop + 1) + ' is only ' + round(r.tone - r.gap) + ' dB over the noise' };
  }
  for (const g of stage('whole loop').groups) for (const loop of g.loops) {
    if (g.name === 'START') {
      const quarter = plan.periodMs / 4, half = plan.periodMs / 2, moved = startMoved(tones, plan, stage('whole loop'), rest, loop);
      const off = ((moved - quarter) % half + half) % half;
      say(loop, g.name, 'whole loop: a quarter of the loop later, off by ms', Math.min(off, half - off), Math.min(off, half - off) <= START_WITHIN_MS);
      continue;
    }
    const { what, of, good } = HEARD[g.name];
    for (const stroke of [0, 1]) { const now = overPasses(heard(stage('whole loop'), loop), stroke), v = of(now, overPasses(restOf.get(loop), stroke)); sayHeard(loop, g.name, 'whole loop, stroke ' + (stroke + 1) + ': ' + what, v, good(v), now, overPasses(restOf.get(loop), stroke)); }
  }
  for (const { loop } of plan.loops) {
    const back = heard(stage('back at rest'), loop);
    const off = Math.max(...[0, 1].map((k) => Math.abs(overPasses(back, k).tone - overPasses(restOf.get(loop), k).tone)));
    say(loop, 'all', 'back at rest: level as before, off by dB', off, off <= AS_BEFORE_DB);
  }
  for (const g of stage('moves').groups) for (const loop of g.loops) {
    const now = heard(stage('moves'), loop), later = heard(stage('moves later'), loop), was = restOf.get(loop);
    const near = Math.abs(overPasses(now, 0).tone - overPasses(was, 0).tone);
    say(loop, g.name, 'move: the stroke before it is as at rest, off by dB', near, near <= AS_BEFORE_DB);
    const [what, v, good] = g.name === 'START'
      ? ['its place is empty, dB', overPasses(now, 1).tone - overPasses(was, 1).tone, (x) => x <= -10]
      : [HEARD[g.name].what, HEARD[g.name].of(overPasses(now, 1), overPasses(was, 1)), HEARD[g.name].good];
    sayHeard(loop, g.name, 'move: ' + what, v, good(v), overPasses(now, 1), overPasses(was, 1));
    const keys = g.name === 'START' || g.name === 'FILTER' ? [] : g.name === 'PITCH' ? ['octave'] : ['tone'];
    const differs = Math.max(spread(now.concat(later), 0, ['tone']), keys.length ? spread(now.concat(later), 1, keys) : 0);
    const steady = overPasses(now.concat(later), keys.length ? 1 : 0);
    if (differs > EVERY_PASS_ALIKE_DB && keys[0] !== 'octave' && steady.tone - steady.gap < A_LEVEL_HOLDS_OVER_NOISE_DB) drown(g.name, loop);
    say(loop, g.name, 'move: twelve passes alike, dB apart', differs, differs <= EVERY_PASS_ALIKE_DB);
  }
  if (drowned.length) return { verdict: 'NOT_MEASURED', why: TOO_NOISY + ' ' + [...new Set(drowned)].join(', ') };
  const last = plan.stages[plan.stages.length - 1];
  const flat = { xruns: last.xruns - rest.xruns, gaps: last.gaps - rest.gaps, late: last.late - rest.late };
  const click = clickAt(dir, plan.clearedAt, 3000, 1000);
  const cut = cutAt(dir, plan.clearedAt, 3000, 1000);
  return { verdict: 'MEASURED', rows, flat, clearDb: click && round(click.louderDb), cutDb: cut ? round(cut.dropDb) : null, contentAfterClear: plan.contentAfterClear, core: last.core };
}

function againstThePassBefore(take, at, before, P) {
  const bend = (from) => sharpestBend(take.samples, ...[from, from + AN_UNDO_IS_HEARD_TO_MS - AN_UNDO_IS_HEARD_FROM_MS].map((ms) => Math.round((ms - take.origin) * take.rate / 1000)));
  const own = at + AN_UNDO_IS_HEARD_FROM_MS, width = AN_UNDO_IS_HEARD_TO_MS - AN_UNDO_IS_HEARD_FROM_MS;
  let most = 0;
  for (let from = own - Math.floor((own - before.from) / P) * P; from + width <= before.from + before.passes * P; from += P) most = Math.max(most, bend(from));
  return most ? db(bend(own) / most) : null;
}

function judgeUndo(dir) {
  const plan = JSON.parse(fs.readFileSync(path.join(dir, 'plan.json'), 'utf8'));
  const take = samplesInTake(dir);
  if (take.lostAudio) return { verdict: 'NOT_MEASURED', why: 'the recorder lost audio' };
  if (take.atTheCeiling) return { verdict: 'NOT_MEASURED', why: take.atTheCeiling };
  if (plan.lostByTheMirror) return { verdict: 'NOT_MEASURED', why: 'the recorder lost audio: the digital output of the MC-420 lost ' + plan.lostByTheMirror + ' blocks' };
  const tones = new Tones(take), P = Math.round(plan.periodMs), zero = plan.stages[0].from;
  const [short, long] = plan.loops;
  const folded = (s, loop) => {
    const sum = new Float64Array(P);
    for (const note of new Set(loop.notes.map((n) => n.note))) {
      const env = tones.envelope(noteHz(note), s.from, s.from + s.passes * plan.periodMs), most = Math.max(...env) || 1;
      for (let ms = 0; ms < env.length; ms++) sum[Math.floor((s.from - zero + ms) % plan.periodMs) % P] += env[ms] / most;
    }
    return sum;
  };
  const loudest = (s) => mean(long.notes.map(({ note }) => db(Math.max(...tones.envelope(noteHz(note), s.from, s.from + s.passes * plan.periodMs)))));
  const rows = [];
  const say = (round_, top, what, value, good) => rows.push({ round: round_ + 1, top, what, value, good });
  for (const before of plan.stages.filter((s) => s.part === 'before')) {
    const after = plan.stages.find((s) => s.part === 'after' && s.round === before.round), gone = plan.stages.find((s) => s.part === 'gone' && s.round === before.round);
    const longMoved = circularLag(folded(before, long), folded(after, long), P);
    const shortP = Math.round(short.lengthMs), byShort = circularLag(folded(before, short), folded(after, short), P);
    const drift = ((byShort + shortP / 2) % shortP + shortP) % shortP - shortP / 2;
    const off = round(longMoved - drift, 2), level = round(loudest(after) - loudest(before));
    say(before.round, before.top, 'the long loop is gone meanwhile', gone.content === 1, gone.content === 1);
    say(before.round, before.top, 'it is back where it would be had it stayed, off by ms', off, Math.abs(off) <= SAME_PLACE_MS);
    say(before.round, before.top, 'it is as loud as before, off by dB', level, Math.abs(level) <= AS_BEFORE_DB);
    const erase = clickAt(dir, before.erasedAt, 3000, 2600);
    if (erase) say(before.round, before.top, 'sharpest bend of the sound at the erase against the 3 s before, dB', round(erase.louderDb), erase.louderDb < A_CLICK_IS_LOUDER_BY_DB);
    const undo = againstThePassBefore(take, after.undoneAt, before, plan.periodMs);
    if (undo !== null) say(before.round, before.top, 'sharpest bend of the sound at the undo against the same place before the erase, dB', round(undo), undo < A_CLICK_IS_LOUDER_BY_DB);
  }
  const last = plan.stages[plan.stages.length - 1], first = plan.stages[0];
  return { verdict: 'MEASURED', rows, flat: { xruns: last.xruns - first.xruns, gaps: last.gaps - first.gaps, late: last.late - first.late }, contentAfterClear: plan.contentAfterClear };
}

module.exports = { judgeDials, judgeUndo, TOO_NOISY };

if (require.main === module) {
  const [mode, dir] = process.argv.slice(2);
  const said = mode === 'dials' ? judgeDials(dir) : judgeUndo(dir);
  for (const row of said.rows || []) if (process.argv[4] === 'all' || !row.good) console.log((row.good ? 'ok    ' : 'WRONG ') + JSON.stringify(row));
  console.log(JSON.stringify({ ...said, rows: said.rows && { good: said.rows.filter((r) => r.good).length, of: said.rows.length } }));
}
