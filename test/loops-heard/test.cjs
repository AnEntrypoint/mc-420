'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { judgeDials, judgeUndo } = require('../../tools/pi-window/loops-heard.cjs');
const { noteHz } = require('../../tools/pi-window/bench-sound.cjs');

const RATE = 48000, ORIGIN = 1.7e12, P = 4000.4, PATH_MS = 11;
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'loops-heard-'));
let failures = 0;
const expect = (what, good, said) => { console.log((good ? 'ok   ' : 'FAIL ') + what + (good ? '' : ': ' + JSON.stringify(said))); if (!good) failures++; };

function written(name, plan, seconds, draw, meta = {}) {
  const dir = path.join(folder, name), sound = new Float64Array(seconds * RATE);
  fs.mkdirSync(dir);
  const tone = (atMs, hz, level, ms, falls = 0) => {
    const begin = Math.round((atMs + PATH_MS) * RATE / 1000), n = Math.round(ms * RATE / 1000);
    for (let i = 0; i < n; i++) if (begin + i >= 0 && begin + i < sound.length) sound[begin + i] += level * Math.min(1, i / 200, (n - i) / 400) * Math.exp(-falls * i / n) * Math.sin(2 * Math.PI * hz * i / RATE);
  };
  draw(tone, sound);
  const bytes = Buffer.alloc(44 + sound.length * 8);
  bytes.writeUInt32LE(RATE, 24);
  let dither = 1;
  sound.forEach((v, i) => { dither = (dither * 16807) % 2147483647; bytes.writeInt32LE(Math.round((v + (dither / 2147483647 - 0.5) * 2e-5) * 2 ** 31), 44 + i * 8); });
  fs.writeFileSync(path.join(dir, 'cap.wav'), bytes);
  fs.writeFileSync(path.join(dir, 'meta.json'), JSON.stringify({ captureClock: [{ origin: ORIGIN }], overruns: 0, ...meta }));
  fs.writeFileSync(path.join(dir, 'plan.json'), JSON.stringify({ ...plan, periodMs: P }));
  return dir;
}

const DIALS = ['FILTER', 'DELAY', 'REVERB', 'PITCH', 'DECAY', 'DRIVE', 'START'];
const MOVING = ['FILTER', 'PITCH', 'DECAY', 'DRIVE', 'START'];
const groups = (names) => names.map((name, n) => ({ name, loops: Array.from({ length: 20 }, (_, l) => l).filter((l) => l % names.length === n) }));
const loops = Array.from({ length: 20 }, (_, loop) => ({ loop, lengthMs: P, notes: [0, 2000].map((half) => ({ note: 60 + 2 * loop, at: half + 100 + (loop * 9 % 20) * 50 })) }));

function dialsTake(name, { noEffect = null, forgets = false, meta, lost = 0, buzzHz = 0, buzzAt = 0.004, tail = 0.003 } = {}) {
  const passes = { rest: 4, 'whole loop': 4, 'back at rest': 4, moves: 6, 'moves later': 6 };
  let pass = 1;
  const stages = Object.entries(passes).map(([stageName, n]) => { const s = { name: stageName, from: ORIGIN + pass * P, passes: n, xruns: 0, gaps: 0, late: 0, core: [], groups: groups(/moves/.test(stageName) ? MOVING : DIALS) }; s.pass = pass; pass += n + 1; return s; });
  const plan = { loops, stages, clearedAt: ORIGIN + (pass + 0.1) * P, contentAfterClear: 0, lostByTheMirror: lost };
  return written(name, plan, Math.ceil((pass + 1) * P / 1000), (tone) => {
    if (buzzHz) tone(0, buzzHz, buzzAt, Math.ceil((pass + 1) * P));
    for (const s of stages) for (let p = 0; p < s.passes; p++) for (const { loop, notes } of loops) for (const [stroke, { note, at }] of notes.entries()) {
      const dial = s.groups.find((g) => g.loops.includes(loop)).name;
      const turned = s.name === 'whole loop' ? dial !== noEffect : /moves/.test(s.name) && stroke === 1 && !(forgets && loop === 7 && s.name === 'moves later');
      const is = (d) => turned && dial === d, moves = /moves/.test(s.name);
      const hz = noteHz(note) * (is('PITCH') ? 2 : 1), when = (s.pass + p) * P + at + (is('START') ? P / 4 : 0);
      if (is('START') && moves) continue;
      tone(when, hz, is('FILTER') ? 0.002 : 0.01, 250, is('DECAY') ? 4 : 0);
      tone(when, 3 * hz, is('DRIVE') ? 0.004 : 0.0008, 250);
      if (is('DELAY') || is('REVERB')) tone(when + 260, hz, is('REVERB') ? tail : 0.003, 1500, 2);
    }
  }, meta);
}

function loudened(dir) {
  const bytes = fs.readFileSync(path.join(dir, 'cap.wav'));
  for (let at = 44; at < bytes.length; at += 8) bytes.writeInt32LE(Math.max(-(2 ** 31), Math.min(2 ** 31 - 1, bytes.readInt32LE(at) * 80)), at);
  fs.writeFileSync(path.join(dir, 'cap.wav'), bytes);
  return dir;
}

function undoTake(name, offMs = 0, ticks = false) {
  const short = { loop: 0, lengthMs: P / 4, notes: [{ note: 50, at: 80 }] };
  const long = { loop: 1, lengthMs: P, notes: [{ note: 63, at: 350 }, { note: 70, at: 1850 }, { note: 77, at: 2600 }] };
  const before = { part: 'before', round: 0, top: false, from: ORIGIN + P, passes: 3, erasedAt: ORIGIN + 4.05 * P, xruns: 0, gaps: 0, late: 0 };
  const after = { part: 'after', round: 0, top: false, from: ORIGIN + 8 * P, passes: 3, undoneAt: ORIGIN + 7.9 * P, xruns: 0, gaps: 0, late: 0 };
  const plan = { loops: [short, long], stages: [before, { part: 'gone', round: 0, content: 1 }, after], contentAfterClear: 0 };
  return written(name, plan, 46, (tone, sound) => {
    if (ticks) sound[Math.round((after.undoneAt - ORIGIN + 200) * RATE / 1000)] += 0.05;
    for (let k = 0; k < 44; k++) tone(k * P / 4 + 80, noteHz(50), 0.01, 250);
    for (const p of [1, 2, 3, 8, 9, 10]) for (const { note, at } of long.notes) tone(p * P + at + (p > 4 ? offMs : 0), noteHz(note), 0.01, 250);
  });
}

const good = judgeDials(dialsTake('good'));
expect('seven dials on twenty loops and moves that repeat are heard', good.verdict === 'MEASURED' && good.rows.length === 118 && good.rows.every((r) => r.good), good.rows ? good.rows.filter((r) => !r.good).slice(0, 8).concat(good.rows.length) : good);
for (const dial of DIALS) {
  const read = judgeDials(dialsTake('without-' + dial, { noEffect: dial }));
  const wrong = (read.rows || []).filter((r) => !r.good);
  expect('a ' + dial + ' without effect is found, and only that', wrong.length > 0 && wrong.every((r) => r.dial === dial && /whole loop/.test(r.what)), wrong.slice(0, 5));
}
const forgot = (judgeDials(dialsTake('forgets', { forgets: true })).rows || []).filter((r) => !r.good);
expect('one loop that loses its move is found', forgot.length > 0 && forgot.every((r) => r.loop === 8), forgot);
expect('a recording that lost audio is not measured', judgeDials(dialsTake('lost', { meta: { overruns: 1 } })).verdict === 'NOT_MEASURED');
const ceiling = judgeDials(loudened(dialsTake('loud')));
expect('a recording that reaches the ceiling of its input is not measured', ceiling.verdict === 'NOT_MEASURED' && /ceiling/.test(ceiling.why), ceiling);
const digital = judgeDials(loudened(dialsTake('loud-digital', { meta: { source: 'alsa_input.usb-aloop_aloop_looper' } })));
expect('the digital output has no input ceiling', digital.verdict === 'MEASURED', digital);
const back = judgeUndo(undoTake('undo'));
expect('a long loop that comes back in its place is heard so', back.rows.every((r) => r.good), back.rows);
const ticked = judgeUndo(undoTake('undo-tick', 0, true)).rows.filter((r) => !r.good);
expect('a click at the undo is found, and only that', ticked.length === 1 && /at the undo/.test(ticked[0].what), ticked);
for (const off of [6, -P / 4, P / 2]) {
  const wrong = judgeUndo(undoTake('undo-' + Math.round(off), off)).rows.filter((r) => !r.good && /place|stayed/.test(r.what));
  expect('a long loop ' + Math.round(off) + ' ms from its place is found', wrong.length === 1 && Math.abs(wrong[0].value - off) < 3, wrong);
}
const { cutAt, CUT_DROP_DB } = require('../../tools/pi-window/bench-sound.cjs');
const clearAt = ORIGIN + 3 * P;
function steadyTake(name, cutMs, samples = 240) {
  const plan = { loops: [], stages: [], clearedAt: clearAt, periodMs: P };
  const dir = written(name, plan, 16, (tone) => { for (let k = 0; k < 80; k++) tone(k * 200, 220 + k * 7, 0.2, 200); });
  if (cutMs !== undefined) {
    const bytes = fs.readFileSync(path.join(dir, 'cap.wav'));
    const at = 44 + Math.round((clearAt + cutMs - ORIGIN) * RATE / 1000) * 8;
    for (let i = 0; i < samples; i++) { bytes.writeInt32LE(0, at + i * 8); bytes.writeInt32LE(0, at + i * 8 + 4); }
    fs.writeFileSync(path.join(dir, 'cap.wav'), bytes);
  }
  return dir;
}
const meta = { capStart: ORIGIN, captureClock: [{ origin: ORIGIN, t: ORIGIN }] };
const plainCut = cutAt(steadyTake('clear-plain'), clearAt, 2900, 1000);
const plantedCut = cutAt(steadyTake('clear-planted', 100), clearAt, 2900, 1000);
expect('a clear of a sounding take is not a cut to silence', plainCut && plainCut.dropDb > CUT_DROP_DB, plainCut);
expect('a planted cut to silence at the clear is found', plantedCut && plantedCut.dropDb < CUT_DROP_DB, plantedCut);
const nullCut = cutAt(steadyTake('clear-null', 100, 48), clearAt, 2900, 1000);
expect('a 1 ms null that comes back at once is not a cut to silence', nullCut && nullCut.dropDb > CUT_DROP_DB, nullCut);

function fadedTake(name, samples) {
  const dir = steadyTake(name);
  const bytes = fs.readFileSync(path.join(dir, 'cap.wav'));
  const from = 44 + Math.round((clearAt + 100 - ORIGIN) * RATE / 1000) * 8;
  for (let at = from, i = 0; at < bytes.length; at += 8, i++) bytes.writeInt32LE(Math.round(bytes.readInt32LE(at) * Math.max(0, 1 - i / samples)), at);
  fs.writeFileSync(path.join(dir, 'cap.wav'), bytes);
  return dir;
}
const faded = cutAt(fadedTake('clear-faded', 240), clearAt, 2900, 1000);
expect('a wipe that fades to silence over 5 ms is not a cut', faded && faded.dropDb > CUT_DROP_DB, faded);
const stopped = cutAt(fadedTake('clear-stopped', 1), clearAt, 2900, 1000);
expect('a sound that stops dead is a cut', stopped && stopped.dropDb < CUT_DROP_DB, stopped);
const slotted = dialsTake('loud-outside');
{
  const bytes = fs.readFileSync(path.join(slotted, 'cap.wav'));
  bytes.writeInt32LE(2 ** 31 - 1, 44 + 100 * 8);
  fs.writeFileSync(path.join(slotted, 'cap.wav'), bytes);
}
expect('a peak outside what is listened to does not throw the take away', judgeDials(slotted).verdict === 'MEASURED', judgeDials(slotted).why);
expect('a digital take that lost blocks is not measured', /lost 3 blocks/.test(judgeDials(dialsTake('lost-blocks', { lost: 3 })).why || ''));

const buried = judgeDials(dialsTake('buzz', { noEffect: 'DRIVE', buzzHz: 3 * noteHz(70) }));
expect('a drive that cannot be told from the noise at its harmonic is not measured', buried.verdict === 'NOT_MEASURED' && /too noisy .* loop 6/.test(buried.why), buried.why || buried.rows.filter((r) => !r.good));

const wavering = judgeDials(dialsTake('hum-by-a-tone', { buzzHz: noteHz(68) + 0.13, buzzAt: 0.0007 }));
expect('passes that differ by no more than the noise beside their tone are not measured', wavering.verdict === 'NOT_MEASURED' && /of loop \d/.test(wavering.why), wavering.why || wavering.rows.filter((r) => !r.good));

const { takeByEar, loopsByEar } = require('../../tools/pi-window/bench-steps.cjs');
async function retaken(dir) {
  const runs = [], notes = [];
  const step = { command: async (_, args) => { runs.push(args); return { code: 0, out: '' }; }, note: (what, value) => notes.push(value) };
  await takeByEar(step, ['take', '--out=' + dir]);
  return { sources: runs.map((args) => args.includes('--source=digital')), notes };
}

(async () => {
  const clipped = await retaken(loudened(dialsTake('loud-bench')));
  expect('a clipped recording is taken again from the digital output, and said so', clipped.sources.join() === 'false,true' && /thrown away .*ceiling/.test(clipped.notes[0]), clipped);
  const clean = await retaken(dialsTake('quiet-bench'));
  expect('a recording below the ceiling stands', clean.sources.join() === 'false', clean);
  const runs = [], out = path.join(folder, 'noisy'), heard = dialsTake('to-copy');
  fs.mkdirSync(path.join(out, 'take'), { recursive: true });
  const step = { out, cfg: { host: 'pi' }, note: () => {}, expect: () => {}, notMeasured: (why) => { throw new Error(why); }, command: async (_, args) => {
    const digitalTake = args.includes('--source=digital');
    runs.push(digitalTake);
    fs.cpSync(heard, path.join(out, 'take'), { recursive: true });
    const meta = path.join(out, 'take', 'meta.json');
    fs.writeFileSync(meta, JSON.stringify({ ...JSON.parse(fs.readFileSync(meta, 'utf8')), source: digitalTake ? 'aloop_looper' : 'Scarlett' }));
    return { code: 0, out: '' };
  } };
  const judged = [{ verdict: 'NOT_MEASURED', why: 'the recording is too noisy to judge the drive of loop 6' }, { verdict: 'MEASURED', flat: {}, rows: [] }];
  const said = await loopsByEar(step, 'dials', () => judged.shift());
  expect('a take too noisy for the drive is taken again from the digital output', said.verdict === 'MEASURED' && runs.join() === 'false,true', runs);
  const lost = { verdict: 'NOT_MEASURED', why: 'the recorder lost audio' };
  runs.length = 0;
  judged.push(lost, { verdict: 'MEASURED', flat: {}, rows: [] });
  expect('a take whose recorder lost audio is taken again', (await loopsByEar(step, 'dials', () => judged.shift())).verdict === 'MEASURED' && runs.length === 2, runs);
  runs.length = 0;
  const gaveUp = await loopsByEar(step, 'dials', () => lost).catch((error) => error.message);
  expect('a recorder that loses every take is given up on', gaveUp === lost.why && runs.length === 3, [gaveUp, runs]);
  fs.rmSync(folder, { recursive: true, force: true });
  console.log(failures ? 'FAIL' : 'PASS');
  process.exit(failures ? 1 : 0);
})();
