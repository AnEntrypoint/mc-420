#!/usr/bin/env node
'use strict';
const dgram = require('dgram');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { execFileSync } = require('child_process');
const readline = require('readline');

const GAPS_MS = [500, 1500, 2000, 2500];
const SURVIVES_EVERYWHERE_MS = 500;
const LOST_EVERYWHERE_MS = 5000;
const TIMEOUTS_MS = [1000, 3000];
const POLL_MS = 20;
const SETTLE_MS = 3000;
const BLIND_MS = 250;
const LAST_PACKETS_MS = 300;
const HOLDER = 'mc-420-link-gap';
const LIVE = '/opt/aloop/aloop';
const KEPT = '/opt/aloop/aloop.before-gap';

const STEPS = [
  'Question: does a 3 s link timeout keep a keyboard that a 1 s timeout loses?',
  '',
  'Before',
  ' 1. Two device binaries (artifact aloop-aarch64-musl of a green pipeline run): c01b2ed1 or 625c7662 waits 3 s, d455a264 or later waits 1 s.',
  ' 2. No loops on the MC-420: every change of binary restarts the sound. The script refuses to start over loops.',
  ' 3. Emulated keyboard: build tools/pi-window/ble-gap-keyboard for an ESP32 (idf.py set-target esp32 build flash), leave it on USB 1 m from the Pi.',
  '    Switch every other Bluetooth keyboard off. Hold the gate pad 3 s and choose GAP KEYBOARD on the portal page.',
  '    Real keyboard instead: --source=hand and a metal tin with a lid. First check that closing it stops the keyboard at all.',
  '',
  'Run (about 25 minutes with the ESP32)',
  ' 4. node tools/pi-window/ble-gap.cjs --pi=<address> --one=<1 s binary> --three=<3 s binary> --name="GAP KEYBOARD" --source=/dev/ttyUSB0 --out=<folder>',
  '    For each binary, twice, in turns: 5 gaps each of 0.5, 1.5, 2 and 2.5 s and one of 5 s, in mixed order.',
  '    The ESP32 cuts the power of its radio and leaves its link running, so neither side is told anything.',
  '',
  'Reading it',
  ' 5. Valid only if every 0.5 s gap is kept and every 5 s gap is lost, on both binaries. Otherwise the radio was not silent, or something else broke the link.',
  ' 6. KEEP 1 s unless a gap of 1.5, 2 or 2.5 s is kept by 3 s in 9 of 10 and lost by 1 s in 9 of 10. Then the table shows how much silence that saves against how long a note hangs.',
  ' 7. The ESP32 ends its own link properly and advertises again. SMK-dee does not, and may not find our hops after a gap. A yes with the ESP32 therefore needs step 4 with --source=hand on the SMK-dee before 3 s returns.',
  '',
  'After',
  ' 8. The script puts the binary it found back and restarts the sound, also when stopped with Ctrl+C. Forget GAP KEYBOARD on the portal page.',
].join('\n');

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const median = (values) => (values.length ? [...values].sort((a, b) => a - b)[Math.floor(values.length / 2)] : null);

function judge(samples, gapAt) {
  const before = samples.filter((s) => s.at <= gapAt);
  if (!before.length || !before[before.length - 1].links) return { invalid: 'not connected before the gap' };
  const blind = samples.some((s, i) => i && s.at - samples[i - 1].at > BLIND_MS);
  if (blind) return { invalid: 'the status was not answered in time' };
  const heard = samples.filter((s, i) => i && s.links && s.packets !== samples[i - 1].packets).map((s) => s.at);
  const last = heard.filter((at) => at <= gapAt + LAST_PACKETS_MS).pop();
  if (last === undefined || last < gapAt - BLIND_MS) return { invalid: 'the keyboard was silent before the gap' };
  const next = heard.find((at) => at > last);
  const dropped = samples.find((s) => s.at > gapAt && !s.links);
  const lost = Boolean(dropped);
  return { lost, silentMs: next === undefined ? null : next - last, noteHangsMs: lost ? dropped.at - last : next === undefined ? null : next - last };
}

function tabulate(trials) {
  const rows = [];
  for (const timeoutMs of TIMEOUTS_MS) {
    for (const gapMs of [...GAPS_MS, LOST_EVERYWHERE_MS]) {
      const all = trials.filter((t) => t.timeoutMs === timeoutMs && t.gapMs === gapMs);
      const good = all.filter((t) => !t.invalid);
      rows.push({
        timeoutMs, gapMs, trials: good.length, invalid: all.length - good.length,
        lost: good.filter((t) => t.lost).length,
        silentMs: median(good.map((t) => (t.silentMs === null ? Infinity : t.silentMs))),
        noteHangsMs: median(good.map((t) => (t.noteHangsMs === null ? Infinity : t.noteHangsMs))),
      });
    }
  }
  return rows;
}

function decide(rows, needed) {
  const row = (timeoutMs, gapMs) => rows.find((r) => r.timeoutMs === timeoutMs && r.gapMs === gapMs);
  for (const r of rows) {
    if (r.trials < (r.gapMs === LOST_EVERYWHERE_MS ? 1 : needed)) return { verdict: 'INVALID', why: 'too few good trials at ' + r.gapMs + ' ms with ' + r.timeoutMs + ' ms' };
  }
  for (const timeoutMs of TIMEOUTS_MS) {
    if (row(timeoutMs, SURVIVES_EVERYWHERE_MS).lost) return { verdict: 'INVALID', why: 'a 0.5 s gap lost the link with ' + timeoutMs + ' ms: something else broke it' };
    const long = row(timeoutMs, LOST_EVERYWHERE_MS);
    if (long.lost !== long.trials) return { verdict: 'INVALID', why: 'a 5 s gap was kept with ' + timeoutMs + ' ms: the radio was not silent' };
  }
  const saved = GAPS_MS.filter((gapMs) => {
    const one = row(1000, gapMs);
    const three = row(3000, gapMs);
    return one.lost >= 0.9 * one.trials && three.lost <= 0.1 * three.trials;
  });
  return saved.length
    ? { verdict: 'THREE_SECONDS_SAVES', why: 'kept only by 3 s: ' + saved.join(', ') + ' ms' }
    : { verdict: 'KEEP_ONE_SECOND', why: 'no gap is reliably kept by 3 s and lost by 1 s' };
}

function mixedOrder(repeats) {
  const order = [];
  for (let i = 0; i < repeats; i++) order.push(...GAPS_MS.map((_, k) => GAPS_MS[(k + i) % GAPS_MS.length]));
  return [...order, LOST_EVERYWHERE_MS];
}

class Status {
  constructor(host) {
    this.host = host;
    this.socket = dgram.createSocket('udp4');
    this.socket.on('message', (m) => {
      try { this.last = { at: performance.now(), status: JSON.parse(m.toString()) }; } catch (e) { return; }
      if (this.samples) this.samples.push({ at: this.last.at, links: this.last.status.ble_midi.links, packets: this.last.status.ble_midi.packets });
    });
    this.socket.on('error', () => {});
  }
  ask() { this.socket.send('status', 4445, this.host); }
  async fresh(waitMs = 1500) {
    const asked = performance.now();
    this.ask();
    while (performance.now() - asked < waitMs) {
      if (this.last && this.last.at > asked) return this.last.status;
      await sleep(10);
    }
    return null;
  }
  watch() {
    this.samples = [];
    this.timer = setInterval(() => this.ask(), POLL_MS);
  }
  unwatch() {
    clearInterval(this.timer);
    const samples = this.samples;
    this.samples = null;
    return samples;
  }
}

class RadioOfTheEsp32 {
  constructor(tty) {
    execFileSync('stty', ['-F', tty, '115200', 'raw', '-echo', '-hupcl']);
    this.fd = fs.openSync(tty, 'r+');
    this.lines = readline.createInterface({ input: fs.createReadStream(null, { fd: this.fd, autoClose: false }) });
  }
  async gap(ms) {
    const said = (word) => new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('the ESP32 did not say ' + word)), ms + 3000);
      const hear = (line) => {
        if (!line.includes(word)) return;
        clearTimeout(timer);
        this.lines.off('line', hear);
        resolve();
      };
      this.lines.on('line', hear);
    });
    const starts = said('GAP_START');
    const ends = said('GAP_END');
    fs.writeSync(this.fd, 'gap ' + ms + '\n');
    await starts;
    const at = performance.now();
    await ends;
    return at;
  }
  close() { this.lines.close(); }
}

class LidOfTheTin {
  async gap(ms) {
    for (const count of ['3', '2', '1']) { process.stdout.write(count + ' '); await sleep(1000); }
    process.stdout.write('\u0007CLOSE\n');
    const at = performance.now();
    await sleep(ms);
    process.stdout.write('\u0007OPEN\n');
    return at;
  }
  close() {}
}

async function connected(status, name, seconds) {
  const until = Date.now() + seconds * 1000;
  let told = false;
  while (Date.now() < until) {
    const s = await status.fresh();
    const ble = s && s.ble_midi;
    if (ble && ble.links === 1 && ble.name === name) return true;
    if (!told && until - Date.now() < seconds * 500) { console.log('waiting for ' + name + ': hold its BT button if it has one'); told = true; }
    await sleep(500);
  }
  return false;
}

async function trial(status, source, name, gapMs) {
  if (!await connected(status, name, 180)) throw new Error(name + ' did not come back within 180 s');
  await sleep(SETTLE_MS);
  status.watch();
  await sleep(500);
  const gapAt = await source.gap(gapMs);
  const until = performance.now() + 20000;
  while (performance.now() < until) {
    await sleep(200);
    const seen = judge(status.samples, gapAt);
    if (!seen.invalid && seen.silentMs !== null && seen.silentMs > LAST_PACKETS_MS) break;
  }
  await sleep(500);
  const samples = status.unwatch();
  return { gapMs, ...judge(samples, gapAt), samples: samples.map((s) => [Math.round(s.at - gapAt), s.links, s.packets]) };
}

const shaOf = (file) => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

async function play(device, status, install, sha) {
  await device.exec(install + ' && rc-service aloop restart', { timeoutMs: 60000 });
  const running = await device.binarySha256();
  if (running !== sha) throw new Error('the Pi holds ' + running + ', not ' + sha);
  for (let i = 0; i < 60; i++) { if (await status.fresh()) return; await sleep(1000); }
  throw new Error('the MC-420 did not answer within 60 s after its restart');
}

async function run(options) {
  const lock = require('../pi-lane/lock');
  const { SshDevice } = require('../pi-lane/device');
  const binaries = { 1000: options.one, 3000: options.three };
  const taken = lock.take(HOLDER, 90);
  if (!taken.ok) throw new Error('the Pi belongs to ' + JSON.stringify(taken.holder));
  const status = new Status(options.pi);
  const device = new SshDevice({ piHost: options.pi, sshPort: 22 });
  let source = null;
  let found = null;
  let stopped = false;
  process.on('SIGINT', () => { stopped = true; console.log('stopping after this gap'); });
  process.on('SIGTERM', () => { stopped = true; });
  const trials = [];
  try {
    const now = await status.fresh();
    if (!now) throw new Error('the MC-420 does not answer');
    if (now.loopers.content || now.loopers.rec) throw new Error('there are loops on the MC-420: clear them first');
    source = options.source === 'hand' ? new LidOfTheTin() : new RadioOfTheEsp32(options.source);
    const sha = await device.binarySha256();
    if (!sha) throw new Error('the running binary could not be read');
    await device.exec('cp ' + LIVE + ' ' + KEPT);
    found = sha;
    const sftp = await new Promise((resolve, reject) => device.client.sftp((e, s) => (e ? reject(e) : resolve(s))));
    for (const timeoutMs of TIMEOUTS_MS) await new Promise((resolve, reject) => sftp.fastPut(binaries[timeoutMs], LIVE + '.' + timeoutMs, (e) => (e ? reject(e) : resolve())));
    sftp.end();
    for (let round = 0; round < options.rounds && !stopped; round++) {
      for (const timeoutMs of TIMEOUTS_MS) {
        if (stopped) break;
        await play(device, status, 'cp ' + LIVE + '.' + timeoutMs + ' ' + LIVE + '.next && chmod 755 ' + LIVE + '.next && mv ' + LIVE + '.next ' + LIVE, shaOf(binaries[timeoutMs]));
        for (const gapMs of mixedOrder(options.repeats)) {
          if (stopped) break;
          const result = { round, timeoutMs, ...await trial(status, source, options.name, gapMs) };
          trials.push(result);
          fs.appendFileSync(path.join(options.out, 'trials.jsonl'), JSON.stringify(result) + '\n');
          console.log(timeoutMs + ' ms, gap ' + gapMs + ': ' + (result.invalid || (result.lost ? 'LOST' : 'kept') + ', silent ' + Math.round(result.silentMs) + ' ms, a note hangs ' + Math.round(result.noteHangsMs) + ' ms'));
        }
      }
    }
  } finally {
    try {
      if (found) await play(device, status, 'mv ' + KEPT + ' ' + LIVE + ' && rm -f ' + LIVE + '.1000 ' + LIVE + '.3000', found);
      if (found) console.log('PUT BACK: the binary that was there');
    } finally {
      if (source) source.close();
      device.close();
      status.socket.close();
      lock.release(HOLDER);
    }
  }
  const rows = tabulate(trials);
  const result = { ...decide(rows, options.rounds * options.repeats * 0.8), rows };
  fs.writeFileSync(path.join(options.out, 'result.json'), JSON.stringify(result, null, 1) + '\n');
  console.table(rows);
  console.log(result.verdict + ': ' + result.why);
  return result.verdict === 'INVALID' ? 3 : 0;
}

function pretendTrial({ timeoutMs, gapMs, radioGoesSilent = true, heals = true, reconnectMs = 1200 }) {
  const samples = [];
  const lostAt = timeoutMs;
  const lost = radioGoesSilent && (gapMs > timeoutMs || (!heals && gapMs > SURVIVES_EVERYWHERE_MS));
  const backAt = lost ? Math.max(gapMs, lostAt) + reconnectMs : gapMs;
  let packets = 1000;
  for (let at = -1000; at < backAt + 1000; at += POLL_MS) {
    const away = lost && at >= lostAt && at < backAt;
    if (lost && at >= lostAt && at - POLL_MS < lostAt) packets = 0;
    if (at < 0 || at >= backAt) packets += 2;
    samples.push({ at, links: away ? 0 : 1, packets });
  }
  return { timeoutMs, gapMs, ...judge(samples, 0) };
}

function selftest() {
  const pretend = (shape) => TIMEOUTS_MS.flatMap((timeoutMs) => mixedOrder(10).map((gapMs) => pretendTrial({ timeoutMs, gapMs, ...shape })));
  const verdictOf = (trials) => decide(tabulate(trials), 8).verdict;
  const one = pretendTrial({ timeoutMs: 1000, gapMs: 2000 });
  const three = pretendTrial({ timeoutMs: 3000, gapMs: 2000 });
  const checks = [
    ['a 2 s gap is lost by 1 s, and its note hangs about 1 s', one.lost && Math.abs(one.noteHangsMs - 1000) < 60 && Math.abs(one.silentMs - 3200) < 60],
    ['a 2 s gap is kept by 3 s, and its note hangs the whole gap', !three.lost && Math.abs(three.noteHangsMs - 2000) < 60],
    ['a link that heals speaks for 3 s', verdictOf(pretend({})) === 'THREE_SECONDS_SAVES'],
    ['a keyboard that never finds back speaks for 1 s', verdictOf(pretend({ heals: false })) === 'KEEP_ONE_SECOND'],
    ['a radio that was never silent makes the run invalid', verdictOf(pretend({ radioGoesSilent: false })) === 'INVALID'],
    ['too few trials make the run invalid', verdictOf(pretend({}).slice(0, 30)) === 'INVALID'],
    ['a status that stops answering makes a trial invalid', Boolean(judge([{ at: -20, links: 1, packets: 1 }, { at: 0, links: 1, packets: 2 }, { at: 900, links: 1, packets: 3 }], 0).invalid)],
  ];
  for (const [what, ok] of checks) console.log((ok ? 'ok   ' : 'FAIL ') + what);
  return checks.every(([, ok]) => ok) ? 0 : 1;
}

function readOptions(argv) {
  const given = Object.fromEntries(argv.filter((a) => a.startsWith('--') && a.includes('=')).map((a) => [a.slice(2, a.indexOf('=')), a.slice(a.indexOf('=') + 1)]));
  const missing = ['pi', 'one', 'three', 'name', 'source', 'out'].filter((k) => !given[k]);
  if (missing.length) throw new Error('missing: ' + missing.map((k) => '--' + k).join(' ') + ' (--steps explains them)');
  if (shaOf(given.one) === shaOf(given.three)) throw new Error('--one and --three are the same binary');
  fs.mkdirSync(given.out, { recursive: true });
  return { rounds: 2, repeats: 5, ...given };
}

if (process.argv.includes('--selftest')) process.exit(selftest());
else if (process.argv.length < 3 || process.argv.includes('--steps')) console.log(STEPS);
else Promise.resolve().then(() => run(readOptions(process.argv.slice(2)))).then((code) => process.exit(code), (e) => { console.error(e.message); process.exit(1); });
