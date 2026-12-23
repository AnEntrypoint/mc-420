#!/usr/bin/env node
const fs = require('fs');
const path = require('path');
const { BorrowedRig, ask, sleep, SHIFT, SYNTH_BUTTON } = require('./borrowed-rig.cjs');
const { record } = require('./scarlett-capture.cjs');

const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
  const [k, v] = a.replace(/^--/, '').split('=');
  return [k, v === undefined ? '1' : v];
}));
if (!opts.out) {
  console.error('usage: node tools/audio/scarlett-session.cjs --out=<dir> [--host=192.168.4.1] [--cycles=6] [--probe=20] [--target=<pipewire source>]');
  process.exit(2);
}
const host = opts.host || '192.168.4.1';
const out = path.resolve(opts.out);
const cycles = Number(opts.cycles || 6);
const probeSeconds = Number(opts.probe || 20);
const PROBE_NOTE = 97;
const LOOPER_PADS = [2, 3, 4, 5];
const SYNTH_CONTOUR_CC = 57;
const SYNTH_SPACE_CC = 53;
const SCALE = [48, 50, 52, 53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72];
const token = process.env.PI_TOKEN || '';
const now = () => Date.now();
const pick = (a) => a[Math.floor(Math.random() * a.length)];

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const events = fs.createWriteStream(path.join(out, 'events.jsonl'));
  const tele = fs.createWriteStream(path.join(out, 'tele.jsonl'));
  const log = fs.createWriteStream(path.join(out, 'log.txt'));
  const rig = await BorrowedRig.open({ host, journal: path.join(out, 'journal.jsonl'), onHands: (n) => console.log('SOMEBODY PLAYS (' + n + ')') });
  const capture = record(out, opts.target);
  rig.startedProcess(capture.pid);
  let running = true;
  const telePoll = (async () => {
    while (running) {
      const t0 = now();
      const r = await ask(host);
      if (r) tele.write(JSON.stringify({ t: t0, j: r }) + '\n');
      await sleep(Math.max(0, 500 - (now() - t0)));
    }
  })();
  const logPoll = (async () => {
    if (!token) return;
    await ask(host, 'LOGTAIL:' + token, 4446, 800);
    while (running) {
      await sleep(2000);
      const r = await ask(host, 'LOGTAIL:' + token, 4446, 800);
      if (r) log.write('@' + now() + '\n' + r);
    }
  })();
  const tx = (bytes, tag, extra) => {
    events.write(JSON.stringify({ t: now(), b: bytes, tag, ...extra }) + '\n');
    rig.send(bytes);
  };
  const pad = async (note, tag) => { tx([0x90, note, 127], tag); await sleep(60); tx([0x80, note, 0], tag + '-off'); };
  const key = async (note, ms, tag) => { tx([0x91, note, 100], tag); await sleep(ms); tx([0x81, note, 0], tag + '-off'); };
  const phrase = async (seconds) => {
    const end = now() + seconds * 1000;
    while (now() < end) { await key(pick(SCALE), 120 + Math.random() * 150, 'play'); await sleep(40 + Math.random() * 120); }
  };
  const probes = async (seconds, phase) => {
    const end = now() + seconds * 1000;
    while (now() < end) {
      tx([0x91, PROBE_NOTE, 110], 'probe', { phase });
      await sleep(120);
      tx([0x81, PROBE_NOTE, 0], 'probe-off', { phase });
      await sleep(850 + Math.random() * 300);
    }
  };
  const clearAll = async () => { events.write(JSON.stringify({ t: now(), tag: 'clearall' }) + '\n'); await rig.clearOwn(); await sleep(1500); };

  let failure = null;
  try {
    await sleep(1500);
    const first = JSON.parse((await ask(host)) || '{}');
    if (!(first.synth && first.synth.engaged)) {
      tx([0x90, SHIFT, 127], 'shift');
      await sleep(150);
      await pad(SYNTH_BUTTON, 'synth-engage');
      await sleep(150);
      tx([0x80, SHIFT, 0], 'shift-off');
      await sleep(800);
    }
    for (let i = 0; i < 64; i++) {
      tx([0xb0, SYNTH_CONTOUR_CC, 0], 'contour-to-pluck');
      tx([0xb0, SYNTH_SPACE_CC, 0], 'space-to-dry');
      await sleep(15);
    }
    await clearAll();
    await probes(probeSeconds, 0);
    for (let c = 1; c <= cycles; c++) {
      events.write(JSON.stringify({ t: now(), tag: 'cycle', c }) + '\n');
      for (const p of LOOPER_PADS) {
        events.write(JSON.stringify({ t: now(), tag: 'arm' + p }) + '\n');
        await rig.startLoop(p - LOOPER_PADS[0]);
        await phrase(p === LOOPER_PADS[0] ? 3.2 : 1.6 + Math.random() * 2);
        await pad(p, 'finish' + p);
        await phrase(1.0);
        await sleep(1000);
      }
      tx([0x90, SHIFT, 127], 'shift');
      await phrase(1.5);
      tx([0x80, SHIFT, 0], 'shift-off');
      await phrase(6);
      await clearAll();
      await probes(probeSeconds, c);
    }
  } catch (e) { failure = e; }
  running = false;
  await Promise.all([telePoll, logPoll]);
  await capture.stop({ host, cycles, probeSeconds });
  events.end(); tele.end(); log.end();
  if (failure) console.log('STOPPED: ' + failure.message);
  const unlike = await rig.giveBack();
  console.log('SESSION_DONE ' + out + ' ' + ((now() - capture.capStart) / 1000).toFixed(1) + ' s');
  process.exit(failure || unlike ? 1 : 0);
})().catch((e) => { console.error('SESSION_FAIL ' + e.message); process.exit(1); });
