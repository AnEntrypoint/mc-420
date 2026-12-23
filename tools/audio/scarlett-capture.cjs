const { spawn, execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const RATE = 48000;
const FRAME_BYTES = 8;
const WAV_HEADER_BYTES = 44;
const CLOCK_SLOT_MS = 5000;
const CLOCK_POLL_MS = 4;
const PIECE_FRAMES = 256;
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

function record(out, target) {
  const source = scarlettSource(target);
  const captureFile = fs.openSync(path.join(out, 'cap.wav'), 'w+');
  fs.writeSync(captureFile, wavHeader(0));
  const recorder = spawn('pw-record', ['--target', source, '--rate', String(RATE), '--format', 's32', '--channels', '2', '--latency', String(PIECE_FRAMES), '--raw', '-'], { env: pwEnv, stdio: ['ignore', captureFile, 'ignore'] });
  const ended = new Promise((r) => recorder.on('close', r));
  const capStart = Date.now();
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
  const stop = async (meta) => {
    recorder.kill('SIGINT');
    await ended;
    clearInterval(readClock);
    const recorded = fs.fstatSync(captureFile).size - WAV_HEADER_BYTES;
    fs.writeSync(captureFile, wavHeader(recorded - (recorded % FRAME_BYTES)), 0, WAV_HEADER_BYTES, 0);
    fs.closeSync(captureFile);
    fs.writeFileSync(path.join(out, 'meta.json'), JSON.stringify({ capStart, source, captureClock, ...meta }));
  };
  return { pid: recorder.pid, capStart, stop };
}

module.exports = { record };
