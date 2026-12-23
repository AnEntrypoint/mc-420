#!/usr/bin/env node
const { execFile } = require('child_process');
const fs = require('fs');
const path = require('path');
const readline = require('readline');
const { record } = require('../audio/scarlett-capture.cjs');

const RATE = 48000;
const FRAME_BYTES = 8;
const WAV_HEADER_BYTES = 44;
const SLICE = RATE / 100;
const SLICE_MS = 10;
const LOOK_MS = 50;
const SILENT_MS = 3000;
const CALIBRATE_MS = 5000;
const CONFIRM_MS = 1500;
const ORIGIN_SLOT_MS = 5000;
const MARKS_AFTER_MS = 4000;
const USB_NAME = 'aloop looper';
const HANDS_ERROR_S = 0.3;

const option = (name, fallback) => {
  const hit = process.argv.find((a) => a.startsWith('--' + name + '='));
  return hit ? hit.slice(name.length + 3) : fallback;
};
const out = option('out');
if (!out) {
  console.error('usage: sd-boot-time.cjs --out=<new dir> [--rounds=5] [--rest=10] [--timeout=120] [--restart="<command>"] [--marks="<command that prints the [boot] lines>"] [--server-log=<http log>] [--link=eno1]');
  process.exit(2);
}
const rounds = Number(option('rounds', 5));
const restMs = Number(option('rest', 10)) * 1000;
const timeoutMs = Number(option('timeout', 120)) * 1000;
const restart = option('restart');
const marks = option('marks');
const serverLog = option('server-log');
const link = option('link', 'eno1');
const sys = process.env.SD_BOOT_SYS || '/sys';
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const now = () => performance.timeOrigin + performance.now();
const db = (x) => 20 * Math.log10(Math.max(x, 1e-9));
const share = (list, p) => [...list].sort((a, b) => a - b)[Math.min(list.length - 1, Math.floor(p * list.length))];

class Ear {
  constructor(file) {
    this.fd = fs.openSync(file, 'r');
    this.levels = [];
    this.origins = [];
    this.timer = setInterval(() => this.look(), LOOK_MS);
  }

  look() {
    const size = fs.fstatSync(this.fd).size - WAV_HEADER_BYTES;
    if (size <= 0) return;
    const t = now();
    const origin = t - (size / FRAME_BYTES / RATE) * 1000;
    const slot = Math.floor(t / ORIGIN_SLOT_MS);
    const last = this.origins[this.origins.length - 1];
    if (!last || last.slot !== slot) this.origins.push({ slot, from: this.levels.length, origin });
    else if (origin < last.origin) last.origin = origin;
    const sliceBytes = SLICE * FRAME_BYTES;
    const slices = Math.floor(size / sliceBytes) - this.levels.length;
    if (slices <= 0) return;
    const data = Buffer.alloc(slices * sliceBytes);
    fs.readSync(this.fd, data, 0, data.length, WAV_HEADER_BYTES + this.levels.length * sliceBytes);
    for (let s = 0; s < slices; s++) {
      let mean = 0;
      let power = 0;
      for (let i = 0; i < SLICE; i++) {
        const x = data.readInt32LE(s * sliceBytes + i * FRAME_BYTES) / 2147483648;
        mean += x / SLICE;
        power += (x * x) / SLICE;
      }
      this.levels.push(Math.sqrt(Math.max(0, power - mean * mean)));
    }
  }

  timeOf(slice) {
    let origin = this.origins[0].origin;
    for (const o of this.origins) if (o.from <= slice) origin = o.origin;
    return origin + slice * SLICE_MS;
  }

  sliceAt(t) {
    let lo = 0;
    let hi = this.levels.length;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (this.timeOf(mid) < t) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }

  close() {
    clearInterval(this.timer);
    fs.closeSync(this.fd);
  }
}

function describeSource(levels, threshold) {
  let longest = 0;
  let run = 0;
  let loud = 0;
  for (const l of levels) {
    if (l > threshold) { loud++; run = 0; } else longest = Math.max(longest, ++run);
  }
  return { gapMs: longest * SLICE_MS, loudShare: loud / levels.length };
}

function firstSound(ear, from, threshold, source) {
  const confirm = Math.round(Math.max(CONFIRM_MS, 2 * source.gapMs) / SLICE_MS);
  const pops = [];
  for (let i = from; i + confirm < ear.levels.length; i++) {
    if (ear.levels[i] <= threshold) continue;
    let loud = 0;
    for (let k = i; k < i + confirm; k++) if (ear.levels[k] > threshold) loud++;
    if (loud / confirm >= source.loudShare / 2) return { slice: i, pops };
    pops.push(ear.timeOf(i));
    while (i + 1 < ear.levels.length && ear.levels[i + 1] > threshold) i++;
  }
  return { slice: -1, pops };
}

async function untilSilent(ear, threshold, from, limitMs) {
  const wanted = SILENT_MS / SLICE_MS;
  for (const end = now() + limitMs; now() < end; await sleep(LOOK_MS)) {
    let run = 0;
    for (let i = ear.levels.length - 1; i >= from && ear.levels[i] <= threshold; i--) run++;
    if (run >= wanted) return ear.levels.length - run;
  }
  return -1;
}

const readText = (file) => { try { return fs.readFileSync(file, 'utf8').trim(); } catch { return ''; } };

function hostSigns() {
  let usb = false;
  const devices = sys + '/bus/usb/devices';
  if (fs.existsSync(devices)) for (const d of fs.readdirSync(devices)) if (readText(devices + '/' + d + '/product') === USB_NAME) usb = true;
  return { cable: readText(sys + '/class/net/' + link + '/carrier') === '1', usb };
}

const rootFetches = () => (serverLog ? (readText(serverLog).match(/GET \/aloop-root\.sqfs/g) || []).length : 0);

function run(command) {
  return new Promise((resolve) => execFile('sh', ['-c', command], { timeout: 30000 }, (error, stdout, stderr) => resolve({ ok: !error, text: stdout + stderr })));
}

const lines = [];
const waiting = [];
const keys = readline.createInterface({ input: process.stdin });
keys.on('line', (l) => { const w = waiting.shift(); if (w) w(now()); else lines.push(l); });
const enter = (text) => { lines.length = 0; console.log(text); return new Promise((r) => waiting.push(r)); };

function readMarks(text) {
  const found = {};
  for (const m of text.matchAll(/\[boot\] (.+?)\s+([0-9.]+) s/g)) found[m[1]] = Number(m[2]);
  return found;
}

async function round(ear, levels, number) {
  const result = { round: number };
  const fetchesBefore = rootFetches();
  let start;
  let from = ear.levels.length;
  if (restart) {
    start = now();
    from = ear.levels.length;
    const sent = await run(restart);
    if (!sent.ok) return { ...result, verdict: 'NOT_MEASURED', why: 'the restart command failed: ' + sent.text.trim().slice(0, 200) };
    from = await untilSilent(ear, levels.threshold, from, 30000);
    if (from < 0) return { ...result, verdict: 'NOT_MEASURED', why: 'the sound never stopped after the restart command' };
    result.silentAfter = (ear.timeOf(from) - start) / 1000;
  } else {
    console.log('Round ' + number + ' of ' + rounds + ': switch the MC-420 off.');
    if (await untilSilent(ear, levels.threshold, from, timeoutMs) < 0) return { ...result, verdict: 'NOT_MEASURED', why: 'the sound never stopped' };
    await sleep(restMs);
    start = await enter('Press Enter at the moment you switch it on.');
    from = ear.sliceAt(start);
  }
  const signs = {};
  let wentAway = !restart;
  let heard = { slice: -1, pops: [] };
  while (now() - start < timeoutMs && heard.slice < 0) {
    const seen = hostSigns();
    if (!seen.usb) wentAway = true;
    if (seen.cable && signs.cable === undefined) signs.cable = (now() - start) / 1000;
    if (seen.usb && wentAway && signs.usb === undefined) signs.usb = (now() - start) / 1000;
    heard = firstSound(ear, from, levels.threshold, levels.source);
    await sleep(LOOK_MS);
  }
  result.pops = heard.pops.map((t) => (t - start) / 1000);
  if (!restart) result.cableAfter = signs.cable;
  result.usbCardAfter = signs.usb;
  if (heard.slice < 0) return { ...result, verdict: 'NOT_BACK', why: 'no sound within ' + timeoutMs / 1000 + ' s' };
  result.sound = (ear.timeOf(heard.slice) - start) / 1000;
  if (marks) {
    await sleep(MARKS_AFTER_MS);
    const read = await run(marks);
    result.marks = readMarks(read.text);
    result.root = (read.text.match(/prebuilt \S+|package-install/) || [])[0];
    if (result.marks['first audio block']) result.beforeTheKernel = result.sound - result.marks['first audio block'];
  }
  if (rootFetches() > fetchesBefore || /https?:/.test(result.root || '')) return { ...result, verdict: 'NOT_FROM_THE_CARD', why: 'it started over the network, not from the card' };
  if (serverLog || result.root) return { ...result, verdict: 'MEASURED' };
  return { ...result, verdict: 'MEASURED', why: 'without --server-log or --marks nothing proves that it started from the card' };
}

(async () => {
  fs.mkdirSync(out);
  const recorder = record(out);
  const results = [];
  let ear;
  const finish = async (code, levels) => {
    if (ear) ear.close();
    await recorder.stop({});
    fs.writeFileSync(path.join(out, 'sd-boot-time.json'), JSON.stringify({ by: restart ? 'restart command' : 'hand', levels, rounds: results }, null, 1));
    process.exit(code);
  };
  process.on('SIGINT', () => finish(130));
  process.on('SIGTERM', () => finish(143));
  await sleep(500);
  ear = new Ear(path.join(out, 'cap.wav'));
  console.log('The MC-420 is on and the sound that goes into it plays. Listening for ' + CALIBRATE_MS / 1000 + ' s.');
  await sleep(CALIBRATE_MS);
  const playing = ear.levels.slice(-CALIBRATE_MS / SLICE_MS + 20);
  if (playing.length < 100) { console.log('REFUSED: the Scarlett records nothing'); return finish(3); }
  const loud = share(playing, 0.95);
  const quiet = Number(option('floor', 0)) || Math.min(share(playing, 0.05), loud / 10);
  const threshold = Math.sqrt(loud * quiet);
  const source = describeSource(playing, threshold);
  const levels = { loudDb: db(loud), thresholdDb: db(threshold), threshold, source };
  if (db(loud) < -70 || source.loudShare === 0) { console.log('REFUSED: nothing plays through the MC-420 (loudest ' + db(loud).toFixed(1) + ' dBFS)'); return finish(3, levels); }
  if (2 * source.gapMs > SILENT_MS) { console.log('REFUSED: the source pauses for ' + source.gapMs + ' ms, use one that sounds more often'); return finish(3, levels); }
  console.log('Source ' + db(loud).toFixed(1) + ' dBFS, its longest pause ' + source.gapMs + ' ms: a result can be late by that much, never early.');
  for (let n = 1; n <= rounds; n++) {
    const r = await round(ear, levels, n);
    results.push(r);
    const shown = r.sound === undefined ? '' : ' sound after ' + r.sound.toFixed(2) + ' s';
    console.log('round ' + n + ': ' + r.verdict + shown + (r.usbCardAfter === undefined ? '' : ', USB-C card after ' + r.usbCardAfter.toFixed(2) + ' s') + (r.beforeTheKernel === undefined ? '' : ', of that before the kernel ' + r.beforeTheKernel.toFixed(2) + ' s') + (r.why ? ' (' + r.why + ')' : ''));
    if (r.verdict === 'NOT_BACK' || r.verdict === 'NOT_FROM_THE_CARD') break;
  }
  const good = results.filter((r) => r.verdict === 'MEASURED').map((r) => r.sound);
  if (good.length === rounds) {
    console.log('POWER-ON TO SOUND: median ' + share(good, 0.5).toFixed(2) + ' s, ' + Math.min(...good).toFixed(2) + ' to ' + Math.max(...good).toFixed(2) + ' s over ' + rounds + (restart ? ' restarts' : ' power-ons, the hand on the switch adds about ' + HANDS_ERROR_S + ' s either way'));
    return finish(0, levels);
  }
  console.log('INCOMPLETE: ' + good.length + ' of ' + rounds + ' measured');
  return finish(1, levels);
})().catch((e) => { console.error(e.message); process.exit(1); });
