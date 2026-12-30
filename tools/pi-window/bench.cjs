#!/usr/bin/env node
'use strict';
const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');
const { BorrowedRig, status, loopsInUse, tapStartStop, clockPlayerStill, NOT_STOPPED, INPUT_NOT_QUIET } = require('../audio/borrowed-rig.cjs');
const lock = require('../pi-lane/lock');
const { PiShell } = require('./bench-remote.cjs');
require('./keep-port-awake.cjs').start();
const { STEPS, NEEDS_THE_USER, LEFT_OUT } = require('./bench-steps.cjs');

const HOLDER = 'mc-420-bench';
const EXIT = { good: 0, failed: 1, refused: 2, played: 3 };
const LOUDEST_MASTER = 0.35;
const RESTARTS = ['none', 'aloop', 'board'];
const DEFAULTS = {
  host: '192.168.137.132', out: null, restarts: 'none', lock: 'own', boots: 1, commit: null, kernel: '6.12.123-aloop-rt', helpers: null,
  tripMs: [5.5, 8], landing: [135, 150], creepMs: 1, pressMs: 3, beatMs: 20, beatSpreadMs: 5, idleSeconds: 60, timeScale: 1, limitScale: 1, lookMs: 250, settleMs: 5000, answerMs: 90000, putBackMs: 150000, lockFile: lock.DEFAULT_LOCK,
};
const pause = (ms) => new Promise((r) => setTimeout(r, ms));

class NotMeasured extends Error {}

const LEVELS_AT_UNITY = [0.5, 0.5];
const stateOf = (s) => ({ loops: loopsInUse(s), inputs: s.input_recordable, levels: s.input_levels || LEVELS_AT_UNITY, synth: s.synth.engaged });

class Step {
  constructor(run, plan) {
    Object.assign(this, { run, plan, cfg: run.cfg, rows: [], cleanups: [], over: false });
    this.out = path.join(run.cfg.out, plan.id);
    this.ended = new Promise((_, reject) => { this.end = (why) => { this.over = true; reject(why); }; });
    this.ended.catch(() => {});
  }

  guarded(promise) {
    if (this.over) return this.ended;
    return Promise.race([promise, this.ended]);
  }

  seconds(n) { return n * 1000 * this.cfg.timeScale; }
  wait(ms) { return this.guarded(pause(ms)); }
  status() { return this.guarded(status(this.cfg.host)); }
  ask(name, args, timeoutMs) { return this.guarded(this.run.shell.ask(name, args, timeoutMs)); }
  onEnd(cleanup) { this.cleanups.push(cleanup); }
  expect(what, value, good, expected) { this.rows.push({ what, value, expected, good: Boolean(good) }); }
  note(what, value) { this.rows.push({ what, value, good: null }); }
  notMeasured(why) { throw new NotMeasured(why); }

  async answers(ms = this.cfg.answerMs) {
    for (const end = Date.now() + ms; Date.now() < end; await this.wait(100)) {
      const s = await this.status();
      if (s) return s;
    }
    throw new Error('the MC-420 did not answer for ' + Math.round(ms / 1000) + ' s');
  }

  async detached(name, args, limitMs) {
    const file = await this.guarded(this.run.shell.start(name, args));
    this.onEnd(() => this.run.shell.forget(file));
    for (const end = Date.now() + limitMs; Date.now() < end; await this.wait(500)) {
      const said = await this.guarded(this.run.shell.read(file)).catch((e) => { if (this.over) throw e; return {}; });
      if (said.done) return said;
    }
    throw new Error('the part on the MC-420 (' + name + ') did not end in ' + Math.round(limitMs / 1000) + ' s');
  }

  async rig({ quiet = true } = {}) {
    fs.mkdirSync(this.out, { recursive: true });
    const opening = BorrowedRig.open({ host: this.cfg.host, journal: path.join(this.out, 'journal-' + this.cleanups.length + '.jsonl'), onHands: (n) => this.run.played(n) });
    this.onEnd(async () => {
      const rig = await opening.catch(() => null);
      if (rig && await rig.giveBack()) this.run.notPutBack.push('own loops, notes, inputs or synth of ' + this.plan.id);
    });
    const rig = await this.guarded(opening);
    if (quiet) await this.guarded(rig.quietInput()).catch((e) => { throw e.exitCode === INPUT_NOT_QUIET ? new NotMeasured(e.message) : e; });
    return rig;
  }

  command(file, args, env = {}) {
    if (this.over) return this.ended;
    const child = spawn(file, args, { stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, ...env } });
    let out = '';
    const ended = new Promise((resolve) => {
      child.on('error', (e) => resolve({ code: -1, out: e.message }));
      child.on('close', (code) => resolve({ code, out }));
    });
    child.stdout.on('data', (d) => { out += d; });
    child.stderr.on('data', (d) => { out += d; });
    this.onEnd(() => { child.kill('SIGTERM'); return ended; });
    return this.guarded(ended);
  }
}

class BenchRun {
  constructor(cfg, shell, deps = {}) {
    Object.assign(this, { cfg, shell, deps, results: [], notPutBack: [], stopped: null, exit: null, facts: {}, token: '', current: null, last: null, hands: null, startedAt: new Date() });
  }

  say(text) { (this.deps.say || console.log)(this.withoutToken(text)); }
  withoutToken(text) { return this.token ? String(text).split(this.token).join('<token>') : String(text); }

  stop(why, exit) {
    if (this.stopped) return;
    this.stopped = why;
    this.exit = exit;
    this.say('STOPPED: ' + why);
    if (this.current) this.current.end(new NotMeasured('stopped: ' + why));
  }

  played(n) { this.stop('somebody plays (' + n + ' MIDI events that are not ours)', EXIT.played); }

  look(s) {
    const own = s.midi.events - s.midi.injected;
    const audio = s.sample_clock ? s.sample_clock.audio_samples : 0;
    const restarted = this.last && (audio < this.last.audio || s.midi.events < this.last.events);
    this.last = { audio, events: s.midi.events };
    if (restarted) {
      this.holdRestarts();
      this.restarts = (this.restarts || 0) + 1;
      this.settledAt = Date.now() + this.cfg.settleMs;
      if (this.current && this.current.plan.kind !== 'aloop' && this.current.plan.kind !== 'board') this.current.expect('aloop keeps running', 'it restarted by itself', false, 'no restart');
    }
    if (this.hands === null || Date.now() < (this.settledAt || 0)) { this.hands = own; return; }
    if (own > this.hands && this.surplusBefore) this.played(own - this.hands);
    this.surplusBefore = own > this.hands;
    const master = s.audio_peak ? s.audio_peak.master : 0;
    if (master >= LOUDEST_MASTER && this.current && this.current.plan.kind !== 'read') this.current.end(new NotMeasured('the output reached ' + master + ' with ' + s.audio_peak.in + ' at the input, louder than the ' + LOUDEST_MASTER + ' allowed'));
  }

  holder() { return this.cfg.lock === 'held' ? process.env.PI_LOCK_HOLDER || HOLDER : HOLDER; }

  async askIfItAnswers(name, args) {
    try { await this.shell.ask(name, args); } catch {}
  }

  async holdRestarts() {
    if (this.holdSeconds) await this.askIfItAnswers('hold_restarts', [this.holdSeconds, this.holder()]);
  }

  tapStartStop(times) { return tapStartStop(this.cfg.host, times); }

  async clockPlayerStill() {
    const known = this.stillSince === (this.restarts || 0);
    const noisy = await clockPlayerStill(this.cfg.host, { known, given: () => this.stopped });
    if (noisy !== NOT_STOPPED) this.stillSince = this.restarts || 0;
    return noisy;
  }

  async watch() {
    while (!this.done) {
      const s = await status(this.cfg.host);
      if (s) this.look(s);
      if (fs.existsSync(this.cfg.lockFile + '.preempt')) this.stop('somebody else needs the MC-420 (lock preempted)', EXIT.played);
      await pause(this.cfg.lookMs);
    }
  }

  async refreshToken() {
    this.token = (await this.shell.token()) || '';
    process.env.PI_TOKEN = this.token;
  }

  async why(plan) {
    const s = await status(this.cfg.host);
    if (!s) return 'the MC-420 does not answer';
    if (plan.kind === 'read') return null;
    if (loopsInUse(s).length) return 'there are loops on the MC-420 that are not ours';
    if (plan.kind === 'play') return null;
    if (s.synth.engaged || s.input_recordable.some((on) => !on) || (s.input_levels || []).some((level) => level !== 0.5)) return 'a restart would lose how the synth or the inputs are set';
    if (s.play && s.play.notes > 0) return 'a restart would lose the played pattern';
    if (s.performance_save && s.performance_save.state !== 'idle') return 'a performance is being saved';
    return null;
  }

  async isAsItWas(before) {
    let now = null;
    for (const end = Date.now() + this.cfg.putBackMs; Date.now() < end; await pause(200)) {
      const s = await status(this.cfg.host);
      if (!s) continue;
      now = stateOf(s);
      if (JSON.stringify(now) === JSON.stringify(before)) return null;
    }
    return now ? 'was ' + JSON.stringify(before) + ', is ' + JSON.stringify(now) : 'the MC-420 does not answer';
  }

  async runStep(plan) {
    const refused = await this.why(plan);
    if (refused) return { state: 'SKIPPED', why: refused, rows: [] };
    const noisy = loopsInUse(await this.firstStatus()).length ? null : await this.clockPlayerStill();
    if (this.stopped) return { state: 'SKIPPED', why: 'stopped before it', rows: [] };
    if (noisy && plan.kind !== 'read') return { state: 'NOT_MEASURED', why: noisy, rows: [] };
    const before = stateOf(await this.firstStatus());
    const step = new Step(this, plan);
    fs.mkdirSync(step.out, { recursive: true });
    this.current = step;
    const limitMs = plan.limit(this.cfg) * 60000 * this.cfg.limitScale;
    const limit = setTimeout(() => step.end(new NotMeasured('took longer than its limit of ' + plan.limit(this.cfg) + ' min')), limitMs);
    let why = null;
    let failed = false;
    try {
      await step.guarded(plan.run(step));
    } catch (e) {
      why = e.message;
      failed = !(e instanceof NotMeasured);
    }
    clearTimeout(limit);
    step.end(new NotMeasured('the step is over'));
    for (const cleanup of step.cleanups.reverse()) {
      await Promise.race([Promise.resolve().then(cleanup), pause(this.cfg.putBackMs)]).catch((e) => this.notPutBack.push(plan.id + ': ' + e.message));
    }
    if (plan.kind !== 'read') {
      const different = await this.isAsItWas(before);
      if (different) {
        this.notPutBack.push('after ' + plan.id + ': ' + different);
        this.stop('the MC-420 is not as it was', EXIT.failed);
      }
    }
    this.current = null;
    const state = failed || step.rows.some((r) => r.good === false) ? 'FAIL' : why || !step.rows.some((r) => r.good) ? 'NOT_MEASURED' : 'PASS';
    return { state, why, rows: step.rows };
  }

  async firstStatus() {
    for (const end = Date.now() + this.cfg.answerMs; Date.now() < end; await pause(200)) {
      const s = await status(this.cfg.host);
      if (s) return s;
    }
    throw new Error('the MC-420 does not answer');
  }

  async go(plans) {
    fs.mkdirSync(this.cfg.out, { recursive: true });
    const minutes = plans.reduce((sum, p) => sum + p.limit(this.cfg), 0) + 15;
    const got = this.cfg.lock === 'held' ? { ok: true } : lock.take(HOLDER, minutes, { file: this.cfg.lockFile });
    if (!got.ok) { this.say('the MC-420 is taken by ' + (got.holder ? got.holder.holder : 'somebody')); return EXIT.refused; }
    const watching = this.watch();
    try {
      if (!(await status(this.cfg.host))) this.stop('the MC-420 does not answer', EXIT.refused);
      for (const end = Date.now() + this.cfg.idleSeconds * 1000; Date.now() < end && !this.stopped;) await pause(100);
      if (!this.stopped) await this.refreshToken();
      if (!this.stopped) this.holdSeconds = minutes * 60;
      for (const plan of plans) {
        if (!this.stopped) await this.holdRestarts();
        const began = Date.now();
        if (!this.stopped) this.say(new Date().toISOString().slice(11, 19) + ' ' + plan.id + ': ' + plan.what);
        const result = this.stopped ? { state: 'SKIPPED', why: 'stopped before it', rows: [] } : await this.runStep(plan).catch((e) => ({ state: 'FAIL', why: e.message, rows: [] }));
        this.results.push({ id: plan.id, item: plan.item, what: plan.what, seconds: Math.round((Date.now() - began) / 1000), ...result });
        this.say('  ' + result.state + (result.why ? ': ' + result.why : ''));
        this.write();
      }
    } catch (e) {
      this.stop(e.message, EXIT.failed);
    } finally {
      this.done = true;
      await watching;
      if (this.holdSeconds && this.cfg.lock !== 'held') await this.askIfItAnswers('let_restarts');
      await Promise.resolve(this.shell.close());
      if (this.cfg.lock !== 'held') {
        lock.release(HOLDER, { file: this.cfg.lockFile });
        fs.rmSync(this.cfg.lockFile + '.preempt', { force: true });
      }
      this.write();
    }
    if (this.exit !== null) return this.exit;
    return this.notPutBack.length || this.results.some((r) => r.state === 'FAIL') ? EXIT.failed : EXIT.good;
  }

  write() {
    const count = (state) => this.results.filter((r) => r.state === state).length;
    const mark = (good) => (good === null ? '' : good ? 'ok' : 'WRONG');
    const cell = (v) => String(typeof v === 'object' ? JSON.stringify(v) : v === undefined ? '' : v).replace(/\|/g, '/');
    const lines = ['# MC-420 bench ' + this.startedAt.toISOString().slice(0, 16).replace('T', ' ') + ' UTC', '',
      'Build ' + (this.facts.commit || 'not read') + '. ' + ['PASS', 'FAIL', 'NOT_MEASURED', 'SKIPPED'].map((s) => count(s) + ' ' + s).join(', ') + '.'];
    if (this.stopped) lines.push('', 'STOPPED: ' + this.stopped);
    lines.push('', this.notPutBack.length ? 'NOT PUT BACK: ' + this.notPutBack.join('; ') : 'Put back: loops, held notes, inputs and synth are as they were before each step.');
    for (const r of this.results) {
      lines.push('', '## ' + r.id + ' (item ' + r.item + '): ' + r.state, '', r.what + '. ' + r.seconds + ' s.' + (r.why ? ' ' + r.why + '.' : ''));
      if (r.rows.length) lines.push('', '| read | value | expected | |', '| --- | --- | --- | --- |', ...r.rows.map((x) => '| ' + [x.what, x.value, x.expected, mark(x.good)].map(cell).join(' | ') + ' |'));
    }
    lines.push('', '## Needs the user', '', ...NEEDS_THE_USER.map((n) => '- ' + n), '', '## Left out', '', ...LEFT_OUT.map((n) => '- ' + n));
    const kitchen = { startedAt: this.startedAt, stopped: this.stopped, notPutBack: this.notPutBack, facts: this.facts, results: this.results };
    fs.writeFileSync(path.join(this.cfg.out, 'report.md'), this.withoutToken(lines.join('\n') + '\n'));
    fs.writeFileSync(path.join(this.cfg.out, 'report.json'), this.withoutToken(JSON.stringify(kitchen, null, 1)) + '\n');
  }
}

function choose(steps, { only, skip, restarts }) {
  const ids = (list) => (list ? String(list).split(',') : []);
  const unknown = [...ids(only), ...ids(skip)].filter((id) => !steps.some((s) => s.id === id));
  if (unknown.length) throw new Error('no step ' + unknown.join(', '));
  if (!RESTARTS.includes(restarts)) throw new Error('--restarts is ' + RESTARTS.join(', '));
  const allowed = (s) => (s.onlyAsked && !ids(only).includes(s.id) ? false : s.kind === 'board' ? restarts === 'board' : s.kind === 'aloop' ? restarts !== 'none' : true);
  const needRestart = steps.filter((s) => ids(only).includes(s.id) && !allowed(s));
  if (needRestart.length) throw new Error(needRestart.map((s) => s.id + ' needs --restarts=' + s.kind).join(', '));
  const chosen = steps.filter((s) => (only ? ids(only).includes(s.id) : true) && !ids(skip).includes(s.id) && allowed(s));
  return only ? chosen.sort((a, b) => ids(only).indexOf(a.id) - ids(only).indexOf(b.id)) : chosen;
}

const KINDS = { read: 'only reads', play: 'plays quietly', aloop: 'STOPS THE SOUND', board: 'RESTARTS THE BOARD' };

function listing(steps, cfg) {
  const rows = steps.map((s) => [s.id, 'item ' + s.item, s.minutes(cfg) + ' min', KINDS[s.kind] + (s.silent ? ', silent ' + s.silent : ''), s.what]);
  const widths = [0, 1, 2, 3].map((k) => Math.max(...rows.map((r) => r[k].length)));
  return rows.map((r) => r.map((c, k) => (k < 4 ? c.padEnd(widths[k]) : c)).join('  ')).join('\n') + '\n' + steps.reduce((sum, s) => sum + s.minutes(cfg), 0) + ' min in all';
}

module.exports = { BenchRun, DEFAULTS, EXIT, choose, listing };

async function main() {
  const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
    const [k, ...v] = a.replace(/^--/, '').split('=');
    return [k, v.length ? v.join('=') : true];
  }));
  const allowed = ['run', 'only', 'skip', 'restarts', 'boots', 'commit', 'kernel', 'helpers', 'host', 'out', 'idle', 'lock'];
  const odd = Object.keys(opts).filter((k) => !allowed.includes(k));
  const cfg = { ...DEFAULTS };
  for (const key of ['restarts', 'commit', 'kernel', 'helpers', 'host', 'out', 'lock']) if (opts[key]) cfg[key] = opts[key];
  if (opts.boots) cfg.boots = Number(opts.boots);
  if (opts.idle) cfg.idleSeconds = Number(opts.idle);
  let plans;
  try {
    if (odd.length) throw new Error('unknown option ' + odd.join(', '));
    if (!['own', 'held'].includes(cfg.lock)) throw new Error('--lock is own or held');
    plans = choose(STEPS, { ...opts, restarts: opts.run || opts.restarts ? cfg.restarts : 'board' });
  } catch (e) {
    console.error(e.message + '\nusage: node tools/pi-window/bench.cjs [--run --out=<new directory>] [--only=ids] [--skip=ids] [--restarts=none|aloop|board] [--boots=1] [--commit=<sha>] [--kernel=<uname -r>] [--helpers=<dir with power-sampler and pmu-blocks>] [--host=<ip>] [--idle=60] [--lock=own|held]');
    return EXIT.refused;
  }
  if (!opts.run) { console.log(listing(plans, cfg)); console.log('nothing was run: add --run --out=<new directory>'); return EXIT.good; }
  if (!cfg.out || fs.existsSync(cfg.out)) { console.error('--out must name a directory that does not exist yet'); return EXIT.refused; }
  cfg.out = path.resolve(cfg.out);
  const { SshDevice } = require('../pi-lane/device');
  const bench = new BenchRun(cfg, new PiShell(new SshDevice({ piHost: cfg.host, sshPort: 22, helperCore: 0 })));
  for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, () => bench.stop('ended by ' + signal, EXIT.failed));
  const code = await bench.go(plans);
  console.log(path.join(cfg.out, 'report.md'));
  return code;
}

if (require.main === module) main().then((code) => process.exit(code), (e) => { console.error(e.message); process.exit(EXIT.failed); });
