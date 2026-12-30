const dgram = require('dgram');
const fs = require('fs');
const net = require('net');
const os = require('os');
const path = require('path');
const { spawn } = require('child_process');
const { BorrowedRig, status, sleep, loopsInUse, SHIFT, SYNTH_BUTTON, INPUT_NOT_QUIET, PSYDUB_DEEP_REST } = require('../../tools/audio/borrowed-rig.cjs');
const { servePage, FakeDials } = require('./page-server.cjs');

const HOST = '127.0.0.42';
const SCENES = ['finishes', 'throws', 'is terminated', 'is killed'];

if (process.argv[2] === '--borrow') {
  (async () => {
    const rig = await BorrowedRig.open({ host: HOST, journal: process.argv[3] });
    await rig.press(14);
    await rig.press(22);
    await rig.shifted(SYNTH_BUTTON);
    await rig.chooseShelfSound(PSYDUB_DEEP_REST);
    await rig.pluckSynth();
    rig.send([0x91, 60, 40]);
    await rig.startLoop(0);
    await rig.finishLoop(0);
    await sleep(200);
    await rig.startLoop(1);
    console.log('BORROWED');
    const how = process.argv[4];
    await sleep(300);
    if (how === 'finishes') process.exit(await rig.giveBack());
    if (how === 'throws') throw new Error('meant');
    await sleep(60000);
  })();
  return;
}

const pi = { inputPeak: 0.002, dials: new FakeDials(), flags: Array(20).fill(0), inputs: [1, 1], synth: false, held: new Set(), events: 0, injected: 0, countedNotYetMarked: 0 };
let shift = false;
const pressedAt = new Map();
function message(a, note, velocity) {
  const key = (a & 15) + ':' + note;
  const down = (a & 0xf0) === 0x90 && velocity > 0;
  if (down) pi.held.add(key); else pi.held.delete(key);
  if (a & 15) return;
  if ((a & 0xf0) === 0xb0) pi.dials.turn(note, velocity);
  if (note === SHIFT) shift = down;
  if (pi.dials.shelfPad(note, down)) return;
  pi.dials.pad(note, down, shift);
  if (down && note === 14) pi.inputs[0] ^= 1;
  if (down && note === 22) pi.inputs[1] ^= 1;
  if (down && note === SYNTH_BUTTON && shift) pi.synth = pi.dials.synthGesture(pi.synth);
  const loop = note - 2;
  if (loop < 0 || loop > 3) return;
  if (down) {
    pressedAt.set(note, { at: Date.now(), settled: pi.flags[loop] === 6 });
    pi.flags[loop] = pi.flags[loop] === 0 ? 12 : 6;
  } else if (pressedAt.get(note)?.settled && Date.now() - pressedAt.get(note).at >= 1000) pi.flags[loop] = 0;
}
const bits = (is) => pi.flags.reduce((set, f, loop) => set | (is(f) ? 1 << loop : 0), 0);
const tele = dgram.createSocket('udp4');
tele.on('message', (_, from) => tele.send(JSON.stringify({
  loopers: { stateflags: pi.flags.map((f) => f || 6), rec: bits((f) => f === 12), content: bits((f) => f === 6) }, input_recordable: pi.inputs, synth: { engaged: pi.synth },
  audio_peak: { in: pi.inputPeak },
  midi: { events: pi.events + (pi.countedNotYetMarked-- > 0 ? 1 : 0), injected: pi.injected },
}), from.port, from.address));
const inject = net.createServer((c) => {
  pi.dials.connected();
  let rest = Buffer.alloc(0);
  c.on('error', () => {});
  c.on('data', (d) => {
    rest = Buffer.concat([rest, d]);
    for (; rest.length >= 3; rest = rest.subarray(3)) { pi.events++; pi.injected++; message(...rest); }
  });
});

let failures = 0;
const expect = (what, ok) => { if (!ok) failures++; console.log((ok ? 'ok   ' : 'FAIL ') + what); };
const until = async (reached, ms) => { for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (reached()) return true; return reached(); };

(async () => {
  await new Promise((r) => tele.bind(4445, HOST, r));
  await new Promise((r) => inject.listen(9401, HOST, r));
  const page = await servePage(HOST, { dials: () => pi.dials });
  process.env.PI_PAGE_PORT = String(page.port);
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'borrowed-rig-'));
  const env = { ...process.env, PI_TOKEN: '' };
  for (const how of SCENES) {
    const p = spawn(process.execPath, [__filename, '--borrow', path.join(folder, 'journal'), how], { env, stdio: ['ignore', 'pipe', 'ignore'] });
    let said = '';
    p.stdout.on('data', (d) => { said += d; });
    await until(() => said.includes('BORROWED'), 10000);
    expect('the script borrowed the rig before it ' + how, pi.flags[0] === 6 && pi.flags[1] === 12 && pi.synth && pi.inputs.join() === '0,0' && pi.held.has('1:60') && pi.dials.like(0, 0) && pi.dials.sound === PSYDUB_DEEP_REST);
    if (how === 'is terminated') p.kill('SIGTERM');
    if (how === 'is killed') p.kill('SIGKILL');
    await until(() => /PUT BACK/.test(said), 20000);
    expect('when it ' + how + ', its loops, notes, inputs, synth, its sound and its dials are put back',
      said.includes('\nPUT BACK') && !loopsInUse(await status(HOST)).length && !pi.synth && pi.inputs.join() === '1,1' && !pi.held.size && pi.dials.like(0.45, 0.3) && pi.dials.sound === 25 && !pi.dials.shelf);
  }
  {
    const p = spawn(process.execPath, [__filename, '--borrow', path.join(folder, 'journal'), 'finishes'], { env, stdio: ['ignore', 'pipe', 'ignore'] });
    let said = '';
    p.stdout.on('data', (d) => { said += d; });
    await until(() => said.includes('BORROWED'), 15000);
    pi.dials.stuck = true;
    const code = await new Promise((r) => p.on('close', r));
    expect('dials that do not come back are said to be not put back', code === 1 && /NOT PUT BACK: CONTOUR was 0\.4\d\d, reads 0\.000, SPACE was 0\.[23]\d\d, reads 0\.000/.test(said) && !/\nPUT BACK/.test(said));
    pi.dials = new FakeDials();
  }
  process.env.PI_TOKEN = '';
  {
    let hands = 0;
    const rig = await BorrowedRig.open({ host: HOST, journal: path.join(folder, 'journal'), onHands: (n) => { hands = n; } });
    for (let n = 0; n < 30; n++) await rig.press(40 + n, 5);
    await sleep(200);
    expect('thirty presses of its own are not somebody playing', hands === 0);
    pi.countedNotYetMarked = 1;
    await until(() => pi.countedNotYetMarked < -3, 2000);
    expect('an own press that is counted but not yet marked is not somebody playing', hands === 0);
    pi.events++;
    await until(() => hands > 0, 2000);
    let refused = false;
    try { rig.send([0x90, 40, 127]); } catch { refused = true; }
    expect('one press by somebody else stops it', hands === 1 && refused);
    await rig.giveBack();
  }
  for (const peak of [0.002, 0.4]) {
    pi.inputPeak = peak;
    const pressed = pi.injected;
    const rig = await BorrowedRig.open({ host: HOST, journal: path.join(folder, 'journal') });
    const refusal = await rig.quietInput(1).then(() => null, (e) => e);
    await rig.giveBack();
    if (peak < 0.01) expect('a quiet input is let through', refusal === null);
    else expect('an input that plays is refused with its level and what to do, without a press', refusal && refusal.exitCode === INPUT_NOT_QUIET && /-8 dBFS.*turn it down/.test(refusal.message) && pi.injected === pressed);
  }
  pi.flags[7] = 6;
  let refused = false;
  try { await BorrowedRig.open({ host: HOST, journal: path.join(folder, 'journal') }); } catch { refused = true; }
  expect('it does not start over somebody else\'s loops', refused && pi.flags[7] === 6);
  fs.rmSync(folder, { recursive: true });
  console.log(failures ? 'FAIL ' + failures : 'PASS');
  process.exit(failures ? 1 : 0);
})();
