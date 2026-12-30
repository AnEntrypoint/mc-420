#!/usr/bin/env node
'use strict';
const fs = require('fs');
const lock = require('../pi-lane/lock');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');
require('./keep-port-awake.cjs').start();
const { STEPS } = require('./bench-steps.cjs');

const REPO = path.resolve(__dirname, '..', '..');
const PLAYED_CODE = 3;
const REFUSED_CODE = 2;
const ATTEMPTS = 3;
const QUIET_LOAD_PER_CPU = 0.5;
const WAITS_FOR_QUIET_AT_MOST_MS = 600000;
const LOOKS_EVERY_MS = 10000;
const IDLE_BEFORE_THE_FIRST_S = 60;
const IDLE_BETWEEN_S = 5;
const THE_COMPUTER_WAS_BUSY = /recorder lost|lost audio|only \d+ of \d+ probes|recording cannot be read/i;

const PLAYED = [
  'build', 'start', 'devices', 'irq', 'firewall', 'portal-idle', 'display-still', 'trip', 'first-loop', 'display-playing',
  'loop-dials', 'loop-undo', 'smk-link', 'full-load', 'load-heat', 'input-level', 'sender-lost', 'ko-start', 'ko-sync', 'page', 'wifi',
  'crash', 'hung', 'cycles', 'start-depth', 'replug', 'cable-out', 'service-stop', 'boot', 'power-cut', 'hour', 'trip-after', 'late-blocks',
];

const PROVES = {
  'loop/start': ['first-loop'],
  'loop/mute': ['loop-dials', 'full-load'],
  'loop/undo': ['loop-undo'],
  'loop/top': ['loop-undo'],
  'loop/moves': ['loop-dials'],
  'tempo/clock': ['ko-start', 'ko-sync'],
  'sound/level': ['input-level'],
  'keep/crash': ['crash'],
  'keep/base': ['power-cut'],
  'plug/replug': ['replug'],
  'plug/smk': ['smk-link'],
  'sound/volume-effects': ['full-load', 'smk-link'],
  'net/portal': ['page'],
  'net/lost': ['sender-lost'],
  'net/wifi': ['wifi'],
  'net/token': ['firewall'],
};

const RESULT_OF = { PASS: 'passed', FAIL: 'failed', NOT_MEASURED: 'not known', SKIPPED: 'not run' };

function functionIds(tsv) {
  return tsv.split('\n').filter((l) => l.trim()).map((l) => l.split('\t')[0]);
}

function linesOf({ ids, results, build, run }) {
  return ids.map((id) => {
    const steps = PROVES[id] || [];
    const checks = steps.map((step) => {
      const own = results.get(step);
      return { name: own ? own.what : step, result: own ? RESULT_OF[own.state] : 'not run', fault: 'none' };
    });
    const verdict = checks.some((c) => c.result === 'failed') ? 'wrong' : checks.length && checks.every((c) => c.result === 'passed') ? 'proven' : 'not known';
    const at = steps.map((step) => results.get(step)?.at).filter(Boolean).sort().at(-1) || new Date().toISOString();
    return { function: id, verdict, build, at, run, checks };
  });
}

function busyComputerIn(result) {
  return result.state === 'NOT_MEASURED' && THE_COMPUTER_WAS_BUSY.test([result.why, ...(result.rows || []).map((r) => r.what + ' ' + r.value)].join(' '));
}

async function playTheNight({ steps, play, load, wait, say }) {
  const results = new Map();
  let stopped = null;
  let first = true;
  for (const step of steps) {
    for (let attempt = 1; !stopped && attempt <= ATTEMPTS; attempt++) {
      const said = await play(step, attempt, first ? IDLE_BEFORE_THE_FIRST_S : IDLE_BETWEEN_S);
      first = false;
      if (said.code === PLAYED_CODE) stopped = 'somebody plays';
      else if (said.code === REFUSED_CODE) stopped = 'the MC-420 is taken or does not answer';
      if (!said.result) break;
      results.set(step, { ...said.result, attempts: attempt });
      say(step + ', take ' + attempt + ': ' + said.result.state + (said.result.why ? ' (' + said.result.why + ')' : ''));
      if (!busyComputerIn(said.result)) break;
      for (let waited = 0; waited < WAITS_FOR_QUIET_AT_MOST_MS && load() > QUIET_LOAD_PER_CPU; waited += LOOKS_EVERY_MS) await wait(LOOKS_EVERY_MS);
    }
    if (stopped) break;
  }
  return { results, stopped };
}

module.exports = { PLAYED, PROVES, allowedWith, linesOf, playTheNight, busyComputerIn, functionIds };

function allowedWith(restarts, id) {
  const kind = STEPS.find((s) => s.id === id)?.kind;
  return kind === 'board' ? restarts === 'board' : kind === 'aloop' ? restarts !== 'none' : true;
}

const NIGHT_HOLDER = 'mc-420-night';
const NIGHT_AT_MOST_MINUTES = 12 * 60;
const EXIT_TAKEN = 2;

async function letRestarts() {
  const { SshDevice } = require('../pi-lane/device');
  const { PiShell } = require('./bench-remote.cjs');
  const shell = new PiShell(new SshDevice({ piHost: '192.168.137.132', sshPort: 22, helperCore: 0 }));
  await shell.ask('let_restarts').catch(() => console.log('the MC-420 did not answer: its hold on restarts runs out by itself'));
  shell.close();
}

function playOnTheBench(out, commit, restarts, helpers) {
  return async (step, attempt, idleSeconds) => {
    const folder = path.join(out, step + '-' + attempt);
    const args = [path.join(REPO, 'tools/pi-window/bench.cjs'), '--run', '--lock=held', '--out=' + folder, '--only=' + step, '--restarts=' + restarts, '--idle=' + idleSeconds, ...(commit ? ['--commit=' + commit] : []), ...(helpers ? ['--helpers=' + helpers] : [])];
    const ran = spawnSync(process.execPath, args, { stdio: 'inherit', env: { ...process.env, PI_LOCK_HOLDER: NIGHT_HOLDER } });
    let result = null;
    let build = null;
    try {
      const report = JSON.parse(fs.readFileSync(path.join(folder, 'report.json'), 'utf8'));
      result = report.results[0] && { ...report.results[0], at: new Date().toISOString() };
      build = report.facts.commit;
    } catch {}
    if (build) playOnTheBench.build = build;
    return { code: ran.status, result };
  };
}

async function main() {
  const opts = Object.fromEntries(process.argv.slice(2).map((a) => { const [k, ...v] = a.replace(/^--/, '').split('='); return [k, v.join('=') || true]; }));
  if (!opts.out || fs.existsSync(opts.out)) { console.error('usage: node tools/pi-window/night.cjs --out=<new directory> [--only=ids] [--commit=<sha>] [--restarts=none|aloop|board] [--helpers=<dir>]'); return 2; }
  const out = path.resolve(opts.out);
  fs.mkdirSync(out, { recursive: true });
  const run = 'night-' + new Date().toISOString().slice(0, 10);
  const restarts = opts.restarts || 'board';
  const play = playOnTheBench(out, opts.commit, restarts, opts.helpers);
  const got = lock.take(NIGHT_HOLDER, NIGHT_AT_MOST_MINUTES);
  if (!got.ok) { console.log('the MC-420 is taken by ' + (got.holder ? got.holder.holder : 'somebody')); return EXIT_TAKEN; }
  const { results, stopped } = await playTheNight({
    steps: (opts.only ? String(opts.only).split(',') : PLAYED).filter((id) => allowedWith(restarts, id)),
    play,
    load: () => os.loadavg()[0] / os.cpus().length,
    wait: (ms) => new Promise((r) => setTimeout(r, ms)),
    say: (text) => console.log(new Date().toISOString().slice(11, 19) + ' ' + text),
  }).finally(async () => {
    await letRestarts();
    lock.release(NIGHT_HOLDER);
  });
  const build = playOnTheBench.build;
  if (!build) { console.log('no step read which build runs: nothing is written'); return 1; }
  const lines = linesOf({ ids: functionIds(fs.readFileSync(path.join(REPO, 'tools/proofs/functions.tsv'), 'utf8')), results, build, run });
  fs.writeFileSync(path.join(out, run + '.jsonl'), lines.map((l) => JSON.stringify(l)).join('\n') + '\n');
  const count = (verdict) => lines.filter((l) => l.verdict === verdict).length;
  console.log('proven ' + count('proven') + ', wrong ' + count('wrong') + ', not known ' + count('not known') + (stopped ? '; STOPPED: ' + stopped : ''));
  console.log(path.join(out, run + '.jsonl'));
  return count('wrong') ? 1 : 0;
}

if (require.main === module) main().then((code) => process.exit(code), (e) => { console.error(e.message); process.exit(1); });
