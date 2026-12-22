#!/usr/bin/env node
const { spawn, execFileSync } = require('child_process');
const fs = require('fs');
const net = require('net');
const dgram = require('dgram');
const path = require('path');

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
const RATE = 48000;
const FRAME_BYTES = 8;
const WAV_HEADER_BYTES = 44;
const CLOCK_SLOT_MS = 5000;
const CLOCK_POLL_MS = 4;
const SHIFT = 0x62;
const LOFI_FX = 69;
const CLEAR_ALL = 0x5b;
const PROBE_NOTE = 97;
const LOOPER_PADS = [2, 3, 4, 5];
const SYNTH_CONTOUR_CC = 57;
const SYNTH_SPACE_CC = 53;
const SCALE = [48, 50, 52, 53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72];
const repo = path.resolve(__dirname, '..', '..');
const token = (fs.readFileSync(path.join(repo, 'config', 'aloop.conf'), 'utf8').match(/^\s*token\s*=\s*(\S+)/m) || [])[1];
const pwEnv = { ...process.env };
if (!fs.existsSync(path.join(pwEnv.XDG_RUNTIME_DIR || '', 'pipewire-0'))) pwEnv.XDG_RUNTIME_DIR = '/run/user/' + process.getuid();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const now = () => Date.now();
const pick = (a) => a[Math.floor(Math.random() * a.length)];

function wavHeader(dataBytes) {
  const h = Buffer.alloc(WAV_HEADER_BYTES);
  h.write('RIFF', 0);
  h.writeUInt32LE(36 + dataBytes, 4);
  h.write('WAVEfmt ', 8);
  h.writeUInt32LE(16, 16);
  h.writeUInt16LE(1, 20);
  h.writeUInt16LE(2, 22);
  h.writeUInt32LE(RATE, 24);
  h.writeUInt32LE(RATE * FRAME_BYTES, 28);
  h.writeUInt16LE(FRAME_BYTES, 32);
  h.writeUInt16LE(32, 34);
  h.write('data', 36);
  h.writeUInt32LE(dataBytes, 40);
  return h;
}

function scarlettSource() {
  if (opts.target) return opts.target;
  const listing = execFileSync('pw-cli', ['ls', 'Node'], { env: pwEnv, timeout: 5000 }).toString();
  const names = [...listing.matchAll(/node\.name = "([^"]+)"/g)].map((m) => m[1]);
  const hit = names.find((n) => /Scarlett/i.test(n) && /^alsa_input/.test(n));
  if (!hit) throw new Error('no Scarlett capture node in PipeWire');
  return hit;
}

function udp(port, payload, waitMs) {
  return new Promise((resolve) => {
    const s = dgram.createSocket('udp4');
    let got = '';
    const t = setTimeout(() => { s.close(); resolve(got); }, waitMs);
    s.on('message', (m) => {
      got += m.toString();
      if (port === 4445) { clearTimeout(t); s.close(); resolve(got); }
    });
    s.send(payload, port, host);
  });
}

function connectInjector() {
  return new Promise((resolve, reject) => {
    const sock = net.connect({ host, port: 9401 }, () => { sock.write(Buffer.from(process.env.PI_TOKEN ? process.env.PI_TOKEN + '\n' : '')); resolve(sock); });
    sock.setNoDelay(true);
    sock.setTimeout(15000);
    sock.on('timeout', () => { sock.destroy(); reject(new Error('tcp/9401 timed out')); });
    sock.on('error', reject);
  });
}

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const events = fs.createWriteStream(path.join(out, 'events.jsonl'));
  const tele = fs.createWriteStream(path.join(out, 'tele.jsonl'));
  const log = fs.createWriteStream(path.join(out, 'log.txt'));
  const source = scarlettSource();
  const wavPath = path.join(out, 'cap.wav');
  const captureFile = fs.openSync(wavPath, 'w+');
  fs.writeSync(captureFile, wavHeader(0));
  const cap = spawn('pw-record', ['--target', source, '--rate', String(RATE), '--format', 's32', '--channels', '2', '--raw', '-'], { env: pwEnv, stdio: ['ignore', captureFile, 'ignore'] });
  const captureEnded = new Promise((r) => cap.on('close', r));
  const capStart = now();
  const captureClock = [];
  let captured = 0;
  const readClock = setInterval(() => {
    const size = fs.fstatSync(captureFile).size - WAV_HEADER_BYTES;
    if (size <= captured) return;
    captured = size;
    const t = performance.timeOrigin + performance.now();
    const origin = t - (captured / FRAME_BYTES / RATE) * 1000;
    const slot = Math.floor((t - capStart) / CLOCK_SLOT_MS);
    const last = captureClock[captureClock.length - 1];
    if (!last || last.slot !== slot) captureClock.push({ slot, t, origin });
    else if (origin < last.origin) Object.assign(last, { t, origin });
  }, CLOCK_POLL_MS);
  let running = true;
  const telePoll = (async () => {
    while (running) {
      const t0 = now();
      const r = await udp(4445, 'status', 1500);
      if (r) tele.write(JSON.stringify({ t: t0, j: r }) + '\n');
      await sleep(Math.max(0, 500 - (now() - t0)));
    }
  })();
  const logPoll = (async () => {
    if (!token) return;
    await udp(4446, 'LOGTAIL:' + token, 800);
    while (running) {
      await sleep(2000);
      const r = await udp(4446, 'LOGTAIL:' + token, 800);
      if (r) log.write('@' + now() + '\n' + r);
    }
  })();
  const sock = await connectInjector();
  const tx = (bytes, tag, extra) => {
    events.write(JSON.stringify({ t: now(), b: bytes, tag, ...extra }) + '\n');
    sock.write(Buffer.from(bytes));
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
  const clearAll = async () => { await pad(CLEAR_ALL, 'clearall'); await sleep(1500); };

  await sleep(1500);
  const first = JSON.parse((await udp(4445, 'status', 1500)) || '{}');
  if (!(first.synth && first.synth.engaged)) {
    tx([0x90, SHIFT, 127], 'shift');
    await sleep(150);
    await pad(LOFI_FX, 'synth-engage');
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
      await pad(p, 'arm' + p);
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
  running = false;
  sock.end();
  await Promise.all([telePoll, logPoll]);
  cap.kill('SIGINT');
  await captureEnded;
  clearInterval(readClock);
  const recorded = fs.fstatSync(captureFile).size - WAV_HEADER_BYTES;
  fs.writeSync(captureFile, wavHeader(recorded - (recorded % FRAME_BYTES)), 0, WAV_HEADER_BYTES, 0);
  fs.closeSync(captureFile);
  fs.writeFileSync(path.join(out, 'meta.json'), JSON.stringify({ capStart, source, host, cycles, probeSeconds, captureClock }));
  events.end(); tele.end(); log.end();
  console.log('SESSION_DONE ' + out + ' ' + ((now() - capStart) / 1000).toFixed(1) + ' s');
})().catch((e) => { console.error('SESSION_FAIL ' + e.message); process.exit(1); });
