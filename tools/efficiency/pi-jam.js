#!/usr/bin/env node
const dgram = require('dgram');
const fs = require('fs');
const net = require('net');

const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
  const [k, v] = a.replace(/^--/, '').split('=');
  return [k, v === undefined ? '1' : v];
}));
if (!opts.host) {
  console.error('usage: node tools/efficiency/pi-jam.js --host=<device ip> [--seconds=1200] [--seed=1] [--out=<telemetry.jsonl>] [--telemetry-port=4445] [--midi-port=9401]');
  process.exit(2);
}
const host = opts.host;
const seconds = Number(opts.seconds || 1200);
const telemetryPort = Number(opts['telemetry-port'] || 4445);
const midiPort = Number(opts['midi-port'] || 9401);
const CYCLE_MS = 240000;
const SHIFT = 0x62, CLEAR_ALL = 0x5b, SYNTH_PAD = 69, DUB_BANK = 67, BUILD_STATION = 68;
const PUNCH = [70, 71], REPEATS = [82, 83, 84, 85, 86], KNOBS = [48, 49, 50, 51, 53, 54, 55, 57], DUB_PITCH = 57, DIAL_MIDDLE = 64;
const LOOPER_PADS = Array.from({ length: 20 }, (_, i) => Math.floor(i / 4) * 8 + 2 + (i % 4));
const SCALE = [48, 50, 52, 53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72];
const sleep = (ms) => new Promise((r) => setTimeout(r, Math.max(0, ms)));

let state = Number(opts.seed || 1) >>> 0;
const random = () => {
  state = (state + 0x6d2b79f5) >>> 0;
  let t = Math.imul(state ^ (state >>> 15), state | 1);
  t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
};
const pick = (list) => list[Math.floor(random() * list.length)];

function status() {
  return new Promise((resolve) => {
    const s = dgram.createSocket('udp4');
    const t = setTimeout(() => { s.close(); resolve(null); }, 900);
    s.on('message', (m) => { clearTimeout(t); s.close(); resolve(JSON.parse(m)); });
    s.send('status', telemetryPort, host);
  });
}

(async () => {
  const midi = net.connect({ host, port: midiPort });
  await new Promise((resolve, reject) => { midi.once('connect', resolve); midi.once('error', reject); });
  midi.setNoDelay(true);
  midi.write(Buffer.from(process.env.PI_TOKEN ? process.env.PI_TOKEN + '\n' : ''));
  let injected = 0;
  const send = (...bytes) => { injected += bytes.length / 3; midi.write(Buffer.from(bytes)); };
  const progress = setInterval(() => process.stderr.write('PI_JAM_SENT ' + injected + '\n'), 250);
  const tap = async (n, ms = 40) => { send(0x90, n, 127); await sleep(ms); send(0x80, n, 0); };
  const play = async (n, ms) => { send(0x91, n, 60 + Math.floor(random() * 60)); await sleep(ms); send(0x81, n, 0); };
  const samples = [];
  let running = true;
  const polling = (async () => {
    while (running) {
      const at = Date.now();
      const s = await status();
      if (s) samples.push({ at, s });
      await sleep(1000 - (Date.now() - at));
    }
  })();
  const first = await status();
  if (!first) throw new Error('no telemetry from ' + host);
  if (!(first.synth && first.synth.engaged)) {
    send(0x90, SHIFT, 127); await sleep(150); await tap(SYNTH_PAD); await sleep(150); send(0x80, SHIFT, 0); await sleep(800);
  }
  const start = Date.now();
  for (let cycle = 0; Date.now() - start < seconds * 1000; cycle++) {
    const begun = start + cycle * CYCLE_MS;
    const at = (s) => sleep(begun + s * 1000 - Date.now());
    const until = (s) => Date.now() < begun + s * 1000 && Date.now() - start < seconds * 1000;
    await tap(CLEAR_ALL, 100);
    await at(1);
    for (let i = 0; i < 20 && until(80); i++) {
      await at(1 + i * 4);
      await tap(LOOPER_PADS[i]);
      const stop = begun + (1 + i * 4) * 1000 + (i === 0 ? 2000 : pick([1000, 2000]));
      while (Date.now() < stop - 260) await play(pick(SCALE), 200);
      await sleep(stop - Date.now());
      await tap(LOOPER_PADS[i]);
    }
    await tap(DUB_BANK);
    for (const knob of KNOBS.slice(0, 4)) send(0xb0, knob, 90);
    while (until(130)) {
      const chord = Array.from({ length: 8 }, () => pick(SCALE));
      chord.forEach((n) => send(0x91, n, 100));
      const knob = pick(KNOBS);
      for (let v = 0; v < 127; v += 3) { send(0xb0, knob, v); await sleep(25); }
      send(0xb0, knob, 60);
      chord.forEach((n) => send(0x81, n, 0));
      await sleep(150);
    }
    await tap(BUILD_STATION);
    for (const knob of KNOBS) send(0xb0, knob, 50);
    while (until(180)) {
      const move = random();
      if (move < 0.3) await tap(pick(PUNCH), 300 + random() * 900);
      else if (move < 0.5) await tap(pick(REPEATS), 200 + random() * 700);
      else if (move < 0.7) await tap(pick(LOOPER_PADS));
      else await play(pick(SCALE), 150);
      await sleep(80 + random() * 200);
    }
    for (const bank of [BUILD_STATION, DUB_BANK]) { await tap(bank); for (const knob of KNOBS) send(0xb0, knob, bank === DUB_BANK && knob === DUB_PITCH ? DIAL_MIDDLE : 0); }
    while (until(215)) await play(pick(SCALE), 120 + random() * 300);
    await at(Math.min(240, (start + seconds * 1000 - begun) / 1000));
  }
  await tap(CLEAR_ALL, 100);
  await sleep(500);
  running = false;
  await polling;
  clearInterval(progress);
  process.stderr.write('PI_JAM_SENT ' + injected + '\n');
  midi.end();
  if (opts.out) fs.writeFileSync(opts.out, samples.map((x) => JSON.stringify(x)).join('\n') + '\n');
  const last = samples[samples.length - 1].s;
  const values = (f) => samples.map((x) => f(x.s)).filter(Number.isFinite).sort((a, b) => a - b);
  const quantile = (list, q) => list[Math.min(list.length - 1, Math.floor(q * list.length))];
  const roundTrip = values((s) => s.alsa_roundtrip_samples);
  console.log(JSON.stringify({
    seconds: Math.round((samples[samples.length - 1].at - samples[0].at) / 1000), samples: samples.length,
    xruns: last.xruns - first.xruns, capture: last.xruns_capture - first.xruns_capture, playback: last.xruns_playback - first.xruns_playback,
    skipped_frames: last.skipped_frames - first.skipped_frames, synth_late: last.synth.late - first.synth.late, synth_shed: last.synth.shed - first.synth.shed,
    synth_load_max: Math.max(...values((s) => s.synth.load)), loops_max: Math.max(...values((s) => s.loopers.wraplen.filter((n) => n > 1).length)),
    core_busy_max: first.core_busy.map((_, i) => Math.max(...values((s) => s.core_busy[i]))),
    core_busy_median: first.core_busy.map((_, i) => quantile(values((s) => s.core_busy[i]), 0.5)),
    round_trip_frames: [quantile(roundTrip, 0.05), quantile(roundTrip, 0.5), quantile(roundTrip, 0.95)],
    injected_messages: injected, midi_events: last.midi.events - first.midi.events,
  }));
})().catch((e) => { console.error('PI_JAM FAILED ' + e.message); process.exit(1); });
