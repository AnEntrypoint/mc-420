const { spawn, execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const RATE = 48000;
const FRAME_BYTES = 8;
const WAV_HEADER_BYTES = 44;
const CLOCK_SLOT_MS = 5000;
const CLOCK_POLL_MS = 4;
const PIECE_FRAMES = 2048;
const PROC = process.env.RECORDER_PROC || '/proc/asound';
const pwEnv = { ...process.env };
if (!fs.existsSync(path.join(pwEnv.XDG_RUNTIME_DIR || '', 'pipewire-0'))) pwEnv.XDG_RUNTIME_DIR = '/run/user/' + process.getuid();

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

function scarlettSource(target) {
  if (target) return target;
  const listing = execFileSync('pw-cli', ['ls', 'Node'], { env: pwEnv, timeout: 5000 }).toString();
  const names = [...listing.matchAll(/node\.name = "([^"]+)"/g)].map((m) => m[1]);
  const hit = names.find((n) => /Scarlett/i.test(n) && /^alsa_input/.test(n));
  if (!hit) throw new Error('no Scarlett capture node in PipeWire');
  return hit;
}

function digitalMaster() {
  const listing = execFileSync('pw-cli', ['ls', 'Node'], { env: pwEnv, timeout: 5000 }).toString();
  return [...listing.matchAll(/node\.name = "(alsa_input[^"]*aloop_looper[^"]*)"/g)].map((m) => m[1])[0] || null;
}

function cardStatusFile(card) {
  try {
    const line = fs.readFileSync(path.join(PROC, 'cards'), 'utf8').split('\n').find((l) => card.test(l) && /^\s*\d+ \[/.test(l));
    const file = path.join(PROC, 'card' + Number(line.trim().split(' ')[0]), 'pcm0c', 'sub0', 'status');
    fs.accessSync(file);
    return file;
  } catch { return null; }
}

const epochMinusMonotonicMs = () => performance.timeOrigin + performance.now() - Number(process.hrtime.bigint()) / 1e6;

function cardCounter(file) {
  const text = fs.readFileSync(file, 'utf8');
  const read = (name) => (text.match(new RegExp('^' + name + '\\s*:\\s*([\\d.]+)', 'm')) || [])[1];
  if (!/RUNNING/.test(text)) return null;
  const t = Number(read('tstamp')) * 1000 + epochMinusMonotonicMs();
  return { t, zero: t - Number(read('hw_ptr')) / RATE * 1000, taken: Number(read('appl_ptr')), started: read('trigger_time') };
}

function record(out, target) {
  const source = scarlettSource(target);
  const captureFile = fs.openSync(path.join(out, 'cap.wav'), 'w+');
  fs.writeSync(captureFile, wavHeader(0));
  const recorder = spawn('pw-record', ['--target', source, '--rate', String(RATE), '--format', 's32', '--channels', '2', '--latency', String(PIECE_FRAMES), '--raw', '-'], { env: pwEnv, stdio: ['ignore', captureFile, 'ignore'] });
  const ended = new Promise((r) => recorder.on('close', r));
  const capStart = Date.now();
  const captureClock = [];
  let lastSecond = [];
  let captured = 0;
  const slotOf = (t) => Math.floor((t - capStart) / CLOCK_SLOT_MS);
  const statusFile = !target ? cardStatusFile(/Scarlett/) : /aloop_looper/.test(target) ? cardStatusFile(/aloop looper/) : null;
  const starts = new Set();
  const byArrival = (size) => {
    const t = performance.timeOrigin + performance.now();
    return { t, zero: t - (size / FRAME_BYTES / RATE) * 1000, before: 0 };
  };
  const byCounter = (size) => {
    const c = cardCounter(statusFile);
    if (c) starts.add(c.started);
    return c && { t: c.t, zero: c.zero, before: c.taken - size / FRAME_BYTES };
  };
  const readClock = setInterval(() => {
    const size = fs.fstatSync(captureFile).size - WAV_HEADER_BYTES;
    if (size <= captured && !statusFile) return;
    if (size <= 0) return;
    captured = size;
    const now = statusFile ? byCounter(size) : byArrival(size);
    if (!now) return;
    lastSecond = lastSecond.filter((r) => r.t > now.t - 1000).concat({ t: now.t, origin: now.zero + now.before / RATE * 1000 });
    const last = captureClock[captureClock.length - 1];
    if (!last || last.slot !== slotOf(now.t)) captureClock.push({ slot: slotOf(now.t), ...now });
    else {
      last.t = now.t;
      last.zero = Math.min(last.zero, now.zero);
      last.before = Math.min(last.before, now.before);
    }
  }, CLOCK_POLL_MS);
  const stop = async (meta) => {
    recorder.kill('SIGINT');
    await ended;
    clearInterval(readClock);
    const recorded = fs.fstatSync(captureFile).size - WAV_HEADER_BYTES;
    fs.writeSync(captureFile, wavHeader(recorded - (recorded % FRAME_BYTES)), 0, WAV_HEADER_BYTES, 0);
    fs.closeSync(captureFile);
    fs.writeFileSync(path.join(out, 'meta.json'), JSON.stringify({ capStart, source, timedBy: statusFile ? 'the counter of the sound card' : 'the arrival of the sound, which may be held back 10 ms and more', overruns: Math.max(0, starts.size - 1), originAtTheEnd: lastSecond.length ? Math.min(...lastSecond.map((r) => r.origin)) : null, captureClock: captureClock.map(({ slot, t, zero, before }) => ({ slot, t, origin: zero + before / RATE * 1000, zero, before })), ...meta }));
  };
  return { pid: recorder.pid, capStart, stop };
}

module.exports = { record, digitalMaster };