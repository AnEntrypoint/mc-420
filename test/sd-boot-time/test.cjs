const { spawn, execFileSync } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');

const TOOL = path.join(__dirname, '../../tools/pi-window/sd-boot-time.cjs');
const CARD_TOOL = path.join(__dirname, '../../tools/pi-window/sd-boot-time-card.sh');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'sd-boot-time-'));
process.on('exit', () => fs.rmSync(work, { recursive: true, force: true }));

let failed = 0;
const check = (what, good, seen) => {
  console.log((good ? 'PASS ' : 'FAIL ') + what + (good ? '' : ': ' + JSON.stringify(seen)));
  if (!good) failed++;
};

const recorder = `#!/usr/bin/env node
const fs = require('fs');
const RATE = 48000;
const SLICE = 480;
const began = Date.now();
let written = 0;
const timer = setInterval(() => {
  const s = JSON.parse(fs.readFileSync(process.env.FAKE_PI_STATE, 'utf8'));
  while (written * 10 < Date.now() - began) {
    const t = began + written * 10;
    const sounding = t < s.offAt || t >= s.soundAt;
    const beat = Math.floor(t / 10) % s.beatSlices < 8;
    const pop = s.popAt && t >= s.popAt && t < s.popAt + 30;
    const level = (sounding && beat ? s.level : 0) + (pop ? 0.2 : 0) + 0.00003;
    const b = Buffer.alloc(SLICE * 8);
    for (let i = 0; i < SLICE; i++) b.writeInt32LE(Math.round(level * 2147483647 * Math.sin(2 * Math.PI * 1000 * (i / RATE))), i * 8);
    fs.writeSync(1, b);
    written++;
  }
}, 20);
process.on('SIGINT', () => { clearInterval(timer); process.exit(0); });
`;

function pi(name, state) {
  const dir = path.join(work, name);
  fs.mkdirSync(dir + '/bin', { recursive: true });
  fs.writeFileSync(dir + '/bin/pw-record', recorder, { mode: 0o755 });
  fs.writeFileSync(dir + '/bin/pw-cli', '#!/bin/sh\necho \'node.name = "alsa_input.usb-Focusrite_Scarlett_Fake"\'\n', { mode: 0o755 });
  const stateFile = dir + '/state.json';
  const http = dir + '/http.log';
  const never = 8.64e15;
  const set = (s) => { fs.writeFileSync(stateFile + '.new', JSON.stringify(s)); fs.renameSync(stateFile + '.new', stateFile); };
  const base = { offAt: never, soundAt: never, beatSlices: 50, level: 0.1, ...state };
  set(base);
  fs.writeFileSync(http, 'GET /aloop-root.sqfs HTTP/1.1\n');
  return { dir, stateFile, http, set, base, never };
}

function measure(p, args, onLine = () => {}) {
  return new Promise((resolve) => {
    const child = spawn(process.execPath, [TOOL, '--out=' + p.dir + '/out', ...args], { env: { ...process.env, PATH: p.dir + '/bin:' + process.env.PATH, FAKE_PI_STATE: p.stateFile, SD_BOOT_SYS: p.dir + '/sys', RECORDER_PROC: p.dir } });
    let text = '';
    let left = '';
    child.stdout.on('data', (d) => {
      text += d;
      left += d;
      const lines = left.split('\n');
      left = lines.pop();
      for (const l of lines) onLine(l, child);
    });
    child.stderr.on('data', (d) => { text += d; });
    const limit = setTimeout(() => child.kill('SIGKILL'), 90000);
    child.on('close', (code) => {
      clearTimeout(limit);
      let report = null;
      try { report = JSON.parse(fs.readFileSync(p.dir + '/out/sd-boot-time.json')); } catch {}
      resolve({ code, text, report });
    });
  });
}

const restartCommand = (p, change) => {
  const file = p.dir + '/restart.cjs';
  fs.writeFileSync(file, "const fs = require('fs'); const f = " + JSON.stringify(p.stateFile) + "; const s = JSON.parse(fs.readFileSync(f)); const t = Date.now(); " + change + "; fs.writeFileSync(f + '.r', JSON.stringify(s)); fs.renameSync(f + '.r', f);");
  return '--restart=node ' + file;
};

async function restarts() {
  const p = pi('restarts', {});
  const marks = '--marks=echo "root: prebuilt aloop-root.sqfs"; echo "[boot] process start 2.900 s"; echo "[boot] first audio block 3.100 s"';
  const r = await measure(p, ['--rounds=2', '--timeout=20', '--server-log=' + p.http, marks, restartCommand(p, 's.offAt = t + 300; s.popAt = t + 4500; s.soundAt = t + 6000')]);
  const rounds = r.report ? r.report.rounds : [];
  check('two restarts are measured', r.code === 0 && rounds.length === 2 && rounds.every((x) => x.verdict === 'MEASURED'), r.text);
  check('the sound is timed from the restart to the first beat, late by one pause at most', rounds.every((x) => x.sound > 5.9 && x.sound < 7.5), rounds.map((x) => x.sound));
  check('a power-on pop is reported and not taken for the sound', rounds.length > 0 && rounds.every((x) => x.pops.length === 1 && Math.abs(x.pops[0] - 4.5) < 0.5), rounds.map((x) => x.pops));
  check("the Pi's own marks split the time", rounds.every((x) => Math.abs(x.beforeTheKernel - (x.sound - 3.1)) < 0.001), rounds.map((x) => x.beforeTheKernel));
}

async function byHand() {
  const p = pi('hand', {});
  const usb = p.dir + '/sys/bus/usb/devices/1-1';
  const r = await measure(p, ['--rounds=1', '--rest=0', '--timeout=20', '--server-log=' + p.http], (line, child) => {
    if (/switch the MC-420 off/.test(line)) p.set({ ...p.base, offAt: Date.now() + 200 });
    if (!/Press Enter/.test(line)) return;
    p.set({ ...p.base, offAt: 0, soundAt: Date.now() + 5000 });
    child.stdin.write('\n');
    setTimeout(() => { fs.mkdirSync(usb, { recursive: true }); fs.writeFileSync(usb + '/product', 'aloop looper\n'); }, 3000);
  });
  const x = r.report && r.report.rounds[0];
  check('a power-on by hand is timed from Enter', r.code === 0 && x.sound > 4.9 && x.sound < 6.5, r.text);
  check('the USB-C card on this computer gives a mark in between', x && x.usbCardAfter > 2.8 && x.usbCardAfter < 4.2, x);
}

async function overTheNetwork() {
  const p = pi('network', {});
  const r = await measure(p, ['--rounds=2', '--timeout=20', '--server-log=' + p.http, restartCommand(p, "s.offAt = t + 200; s.soundAt = t + 4000; fs.appendFileSync(" + JSON.stringify(p.http) + ", 'GET /aloop-root.sqfs HTTP/1.1\\n')")]);
  check('a start over the network is not counted as one from the card', r.code === 1 && r.report.rounds.length === 1 && r.report.rounds[0].verdict === 'NOT_FROM_THE_CARD', r.text);
}

async function neverBack() {
  const p = pi('silent', {});
  const r = await measure(p, ['--rounds=2', '--timeout=6', restartCommand(p, 's.offAt = t + 200')]);
  check('a Pi that stays silent ends the run', r.code === 1 && r.report.rounds.length === 1 && r.report.rounds[0].verdict === 'NOT_BACK', r.text);
}

async function refusals() {
  const slow = pi('slow', { beatSlices: 190 });
  const quiet = pi('quiet', { level: 0.00001 });
  const [a, b] = await Promise.all([measure(slow, ['--rounds=1']), measure(quiet, ['--rounds=1'])]);
  check('a source with long pauses is refused', a.code === 3 && /pauses for/.test(a.text), a.text);
  check('silence is refused', b.code === 3 && /nothing plays/.test(b.text), b.text);
}

function card() {
  const dir = path.join(work, 'card');
  const src = path.join(work, 'overlay');
  fs.mkdirSync(dir);
  fs.mkdirSync(src + '/opt/aloop', { recursive: true });
  fs.writeFileSync(src + '/opt/aloop/aloop', 'program', { mode: 0o755 });
  fs.writeFileSync(dir + '/config.txt', '');
  const overlay = dir + '/aloop.apkovl.tar.gz';
  execFileSync('tar', ['-C', src, '-czf', overlay, '.']);
  const flashed = fs.readFileSync(overlay);
  execFileSync('sh', [CARD_TOOL, dir]);
  execFileSync('sh', [CARD_TOOL, dir]);
  const list = execFileSync('tar', ['-tzvf', overlay]).toString();
  check('a prepared card asks for an address and keeps its programs executable', /-rwxr-xr-x .*opt\/aloop\/aloop/.test(list) && (list.match(/runlevels\/default\/networking/g) || []).length === 1 && /etc\/network\/interfaces/.test(list), list);
  execFileSync('sh', [CARD_TOOL, dir, 'undo']);
  check('undo gives the card back byte for byte', fs.readFileSync(overlay).equals(flashed) && fs.readdirSync(dir).length === 2, fs.readdirSync(dir));
}

(async () => {
  card();
  await Promise.all([restarts(), byHand(), overTheNetwork(), neverBack(), refusals()]);
  console.log(failed ? failed + ' FAILED' : 'sd-boot-time: PASS');
  process.exit(failed ? 1 : 0);
})();
