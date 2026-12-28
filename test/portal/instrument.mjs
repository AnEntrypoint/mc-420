import { createHmac } from 'node:crypto';
import { createSocket } from 'node:dgram';
import { spawn } from 'node:child_process';
import { openSync, writeSync } from 'node:fs';

const [port, token, midiOut, fault = 'none'] = process.argv.slice(2);
const SLOW_GUEST = 75, PAIRS = 8, WINDOW_MS = 3000, TELLING_WINDOWS = 4, STALLED_DROPOUTS = 50;
if (!token) { console.error('usage: node test/portal/instrument.mjs <port> <token of browser aa11> [raw MIDI device wired to the instrument, when it has sound] [none|portal|slow]'); process.exit(2); }
let failures = 0;
const check = (name, good, detail = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good || detail === '' ? '' : ': ' + detail)); if (!good) failures++; };
const pause = (ms) => new Promise((done) => setTimeout(done, ms));

class Browser {
  bytes = Buffer.alloc(910); frames = 0; events = []; midi = []; waiting = new Map(); next = 1;
  constructor() {
    this.socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
    this.socket.binaryType = 'arraybuffer';
    this.socket.onmessage = ({ data }) => {
      if (typeof data === 'string') {
        const m = JSON.parse(data);
        if (m.ev) { this.events.push(m); return; }
        const [done, fail] = this.waiting.get(m.id);
        if ('e' in m) fail(new Error(m.e)); else done(m.r);
        return;
      }
      const b = Buffer.from(data);
      if (b[0] === 0) b.copy(this.bytes, 0, 1);
      if (b[0] === 1) for (let at = 1; at < b.length; at += 3 + b[at + 2]) b.copy(this.bytes, b.readUInt16LE(at), at + 3, at + 3 + b[at + 2]);
      if (b[0] < 2) this.frames++;
      if (b[0] === 5) for (let at = 1; at + 48 <= b.length; at += 48) this.midi.push({ mapped: b[at + 9], in: [...b.subarray(at + 10, at + 13)], out: [...b.subarray(at + 13, at + 16)], controller: b.toString('utf8', at + 16, at + 48).replace(/\0.*$/s, '') });
    };
  }
  call(m, p = {}) { const id = this.next++; return new Promise((done, fail) => { this.waiting.set(id, [done, fail]); this.socket.send(JSON.stringify({ id, m, p })); }); }
  async event(name) { for (let i = 0; i < 200; i++) { const e = this.events.find((x) => x.ev === name); if (e) return e; await pause(50); } throw new Error('no ' + name + ' event'); }
  note(note, down) { this.socket.send(new Uint8Array([3, down ? 0x90 : 0x80, note, down ? 100 : 0])); }
  async tap(note) { this.note(note, true); await pause(60); this.note(note, false); await pause(250); }
  dial(index, value) { const raw = Math.round(value * 65535); this.socket.send(new Uint8Array([4, index, raw & 255, raw >> 8])); }
  led(note) { return this.bytes[280 + note]; }
  dialAt(index) { return this.bytes.readUInt16LE(104 + index * 2) / 65535; }
  loop(index) { return this.bytes[120 + index * 8 + 2]; }
  beatAt(us) { return this.bytes.readDoubleLE(24) + (us - Number(this.bytes.readBigInt64LE(16))) * this.bytes.readDoubleLE(32) / 6e7; }
  flag(bit) { return (this.bytes.readUInt32LE(56) >>> bit & 1) === 1; }
}

const median = (list) => [...list].sort((a, b) => a - b)[list.length >> 1];
const nowUs = () => Number(process.hrtime.bigint() / 1000n);

async function askStatus() {
  for (let attempt = 0; attempt < 40; attempt++) {
    const udp = createSocket('udp4');
    const asked = nowUs();
    const reply = new Promise((done) => udp.once('message', (data) => done({ asked, at: nowUs(), status: JSON.parse(data) })));
    udp.send('status', 4445, '127.0.0.1');
    const answer = await Promise.race([reply, pause(500)]);
    udp.close();
    if (answer) return answer;
  }
  throw new Error('the instrument answered none of 40 status requests');
}
const instrumentStatus = async () => (await askStatus()).status;

function fieldsNamed(value, pattern, path = '') {
  if (value === null || typeof value !== 'object') return [];
  return Object.entries(value).flatMap(([key, inner]) => (pattern.test(key) && typeof inner !== 'object' ? [path + key + '=' + inner] : fieldsNamed(inner, pattern, path + key + '.')));
}

async function clockDistancesMs(one) {
  const distances = [];
  for (let i = 0; i < 200; i++) {
    const { asked, at, status } = await askStatus();
    const bpm = one.bytes.readDoubleLE(32), beat = status.sample_clock.master_phase_samples * bpm / 60 / 48000;
    const apart = beat - one.beatAt((asked + at) / 2);
    distances.push((apart - Math.round(apart)) * 60000 / bpm);
    await pause(30);
  }
  return distances;
}

const dropouts = async () => { const s = await instrumentStatus(); return s.xruns + s.skipped_frames; };
const endAs = (code, words) => { console.log(words); process.exit(code); };

function starve() {
  const burner = spawn('sh', [new URL('starve.sh', import.meta.url).pathname], { detached: true, stdio: 'ignore' });
  return () => process.kill(-burner.pid, 'SIGKILL');
}

async function dropoutsWhile(work) {
  const before = await dropouts();
  await work(performance.now() + WINDOW_MS);
  return await dropouts() - before;
}

async function judgeDropouts(one) {
  const other = new Browser();
  await other.event('hello');
  const visible = (on) => Promise.all([one.call('view', { visible: on, monitor: on }), other.call('view', { visible: on, monitor: false })]);
  const asleep = [], working = [];
  const stopStarving = fault === 'slow' ? starve() : null;
  for (let pair = 0; pair < PAIRS; pair++) {
    const measureAsleep = async () => {
      await visible(false);
      await pause(300);
      asleep.push(await dropoutsWhile((until) => pause(until - performance.now())));
    };
    const measureWorking = async () => {
      await visible(true);
      await pause(300);
      const stop = fault === 'portal' ? starve() : null;
      try { working.push(await dropoutsWhile(async (until) => { for (let step = 0; performance.now() < until; step++) { one.dial(1, 0.5 + 0.4 * Math.sin(step / 20)); await pause(16); } })); } finally { stop?.(); }
    };
    for (const measure of pair % 2 ? [measureWorking, measureAsleep] : [measureAsleep, measureWorking]) await measure();
  }
  stopStarving?.();
  other.socket.close();
  await visibleAgain(one);
  const hit = (windows) => windows.filter((n) => n > 0).length;
  console.log('dropouts in ' + WINDOW_MS / 1000 + ' s windows: portal asleep ' + asleep.join(' ') + '; portal working ' + working.join(' '));
  const portalCosts = hit(working) - hit(asleep) >= TELLING_WINDOWS;
  if (!portalCosts && hit(asleep) >= 2) endAs(SLOW_GUEST, 'slow guest: the sound drops out with the portal asleep too, so nothing here is judged');
  check('the portal at work costs the sound no dropouts', !portalCosts, hit(working) + ' of ' + PAIRS + ' windows against ' + hit(asleep) + ' with it asleep');
  return !portalCosts;
}

async function visibleAgain(one) {
  one.dial(1, 0.1);
  await one.call('view', { visible: true, monitor: true });
  await pause(400);
}

async function withSound(one) {
  const portalBlamed = !(await judgeDropouts(one));
  const dropoutsBefore = await dropouts();
  const modes = [one.bytes[87]];
  for (let i = 0; i < 3; i++) { await one.tap(30); await pause(500); modes.push(one.bytes[87]); console.log('press ' + (i + 1) + ': portal mode ' + one.bytes[87] + ', light ' + one.led(30) + '; instrument ' + fieldsNamed(await instrumentStatus(), /pattern|play_mode|mode$/).join(' ')); }
  check('the play mode pad goes round its three modes', modes.join() === '0,1,2,0', modes.join());

  await one.tap(2);
  await pause(400);
  check('a loop pad starts recording', (one.loop(0) & 1) === 1, String(one.loop(0)));
  await pause(1300);
  await one.tap(2);
  await pause(2500);
  check('and a second press plays the loop', (one.loop(0) & 7) === 6, String(one.loop(0)));
  check('the beat timeline is valid', one.flag(15) && one.bytes.readDoubleLE(32) > 0);
  const distances = await clockDistancesMs(one), early = median(distances.slice(0, 100)), late = median(distances.slice(100));
  const latency = one.bytes.readFloatLE(52) / 1000;
  console.log('beat: ' + fieldsNamed(await instrumentStatus(), /latency|xruns|bpm|phase/).join(' '));
  console.log('beat: the instrument clock is ' + early.toFixed(2) + ' then ' + late.toFixed(2) + ' ms ahead of the heard beat, output latency ' + latency.toFixed(2) + ' ms');
  check('the timeline keeps time with the sample clock', Math.abs(late - early) < 3);
  check('and sits within 5 ms of where the output latency puts it', Math.abs(median(distances) - latency) < 5);

  const dropped = await dropouts() - dropoutsBefore;
  if (!portalBlamed && failures && dropped >= STALLED_DROPOUTS) endAs(SLOW_GUEST, 'slow guest: ' + dropped + ' dropouts during the timed checks, after the portal was shown to cause none');

  const wire = openSync(midiOut, 'w'), play = async (...bytes) => { writeSync(wire, Buffer.from(bytes)); await pause(300); };
  one.midi.length = 0;
  await play(0x90, 36, 100, 0x80, 36, 0);
  check('a key on a wired keyboard reaches the live view', one.midi.some((e) => e.in[0] === 0x90 && e.in[1] === 36), JSON.stringify(one.midi));
  const name = one.midi[0]?.controller;
  await one.call('map.set', { text: name + '|note 0 36 note 0 98 direct\n' + name + '|note 9 36 note 0 6 direct\n' });
  await pause(500);
  await play(0x90, 36, 100);
  check('a learned key does its new job', one.flag(5));
  await play(0x99, 36, 100);
  await play(0x80, 36, 0);
  check('and lets go while a pad on the same note is held', !one.flag(5));
  await play(0x89, 36, 0);
  await one.call('map.set', { text: '' });
  await one.tap(81);
}

try {
  const one = new Browser();
  const { nonce } = await one.event('hello');
  await one.call('auth', { id: 'aa11', mac: createHmac('sha256', token).update(nonce).digest('hex') });
  await one.call('view', { visible: true, monitor: true });
  for (let i = 0; i < 200 && !one.frames; i++) await pause(50);
  check('the real instrument answers with a frame', one.frames > 0 && one.bytes.readUInt32LE(0) === 0x3032344D);
  await pause(1500);
  await one.tap(68);
  check('BUILD takes the dials', one.bytes[91] === 2, String(one.bytes[91]));
  await one.tap(67);
  check('the dub bank takes them back', one.bytes[91] === 0, String(one.bytes[91]));
  one.dial(1, 0.5);
  await pause(400);
  check('a dial lands where it was put', Math.abs(one.dialAt(1) - 0.5) < 0.02, String(one.dialAt(1)));
  one.dial(1, 0.1);
  await pause(400);
  check('and follows without a pick-up', Math.abs(one.dialAt(1) - 0.1) < 0.02, String(one.dialAt(1)));
  check('both inputs start at unity', [440, 442].every((at) => Math.abs(one.bytes.readUInt16LE(at) / 65535 - 0.5) < 0.001));
  one.dial(9, 0.25);
  await pause(400);
  check('the level of input 2 is set from a page, and only that one', Math.abs(one.bytes.readUInt16LE(442) / 65535 - 0.25) < 0.001 && Math.abs(one.bytes.readUInt16LE(440) / 65535 - 0.5) < 0.001, one.bytes.readUInt16LE(440) + ' ' + one.bytes.readUInt16LE(442));
  one.dial(9, 0.5);
  await pause(400);
  one.note(98, true);
  await pause(300);
  check('shift is seen as held', one.flag(5));
  one.note(98, false);
  await pause(300);
  check('and let go', !one.flag(5));
  one.note(98, true);
  await pause(200);
  one.socket.send(JSON.stringify({ id: 999, m: 'view', p: { visible: false } }));
  one.waiting.set(999, [() => null, () => null]);
  await pause(300);
  await one.call('view', { visible: true, monitor: true });
  await pause(400);
  check('a page that goes away lets go of its keys', !one.flag(5));
  if (midiOut) await withSound(one);
  const two = new Browser();
  await two.event('hello');
  await two.call('view', { visible: true, monitor: false });
  const pairing = two.call('pair', { name: 'Second' });
  await two.event('approve');
  await pause(500);
  check('the approve pad blinks green', one.led(7) === 2, String(one.led(7)));
  await one.tap(7);
  check('a tap of it, as in playing, pairs nobody', one.led(7) === 2, String(one.led(7)));
  one.note(7, true);
  await pause(3400);
  check('held for three seconds it stays green', one.led(7) === 1, String(one.led(7)));
  one.note(7, false);
  const paired = await Promise.race([pairing, pause(3000)]);
  check('and letting go then pairs the browser', paired?.token?.length === 64);
  const status = await one.call('status');
  check('the status query parses', typeof status.xruns === 'number');
  console.log('dial page ' + one.bytes[91] + ', bluetooth radio ' + one.bytes[97] + ', timeline ' + one.flag(15) + ', bpm ' + one.bytes.readDoubleLE(32));
} catch (e) {
  check('the run finished', false, e.stack);
}
console.log(failures ? failures + ' checks failed' : 'the portal drives the real instrument');
process.exit(failures ? 1 : 0);
