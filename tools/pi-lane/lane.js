#!/usr/bin/env node
'use strict';
const dgram = require('dgram');
const fs = require('fs');
const net = require('net');
const path = require('path');
const { spawn } = require('child_process');
const lock = require('./lock');
const github = require('./github');
const { servedBuild, identity, SERVED_RECORD } = require('./served');
const { SshDevice } = require('./device');

const REPO_DIR = path.resolve(__dirname, '..', '..');
const LANE_HOLDER = 'pi-lane';
const NOW_THROTTLE_BITS = 0xf;
const DEFAULTS = {
  repo: 'AnEntrypoint/mc-420',
  apiBase: 'https://api.github.com',
  workflows: ['pipeline.yml', 'build-binary.yml'],
  piHost: '192.168.137.132',
  sshPort: 22,
  telemetryPort: 4445,
  midiPort: 9401,
  remotePort: 4446,
  helperCore: 0,
  board: 'auto',
  servedRoot: path.join(REPO_DIR, '.netboot-serve'),
  servedShaFile: path.join(REPO_DIR, '.netboot-update-sha'),
  work: path.join(REPO_DIR, '.gm', 'pi-lane'),
  lockFile: lock.DEFAULT_LOCK,
  helpersDir: null,
  tokenFile: null,
  rebootTokenFile: null,
  rebootStale: true,
  rebootAfterSeconds: 120,
  pollSeconds: 30,
  settleSeconds: 180,
  bootTimeoutSeconds: 600,
  idleSeconds: 60,
  minutes: 20,
  seed: 1,
  playedTolerance: 12,
  maxRetries: 3,
  scarlett: { probeSeconds: 0, target: null },
  python: 'python3',
  thresholds: { xruns: 0 },
};

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const cleanups = new Set();

function onCleanup(fn) {
  cleanups.add(fn);
  return () => cleanups.delete(fn);
}

function stopOnSignals() {
  for (const signal of ['SIGINT', 'SIGTERM']) {
    process.once(signal, async () => {
      say('stopping on', signal);
      await Promise.race([Promise.all([...cleanups].map((fn) => Promise.resolve().then(fn).catch(() => {}))), sleep(15000)]);
      process.exit(130);
    });
  }
}
const say = (...parts) => console.log('[pi-lane] ' + parts.join(' '));

function options(argv) {
  return Object.fromEntries(argv.filter((a) => a.startsWith('--')).map((a) => {
    const [k, ...v] = a.slice(2).split('=');
    return [k, v.length ? v.join('=') : true];
  }));
}

function loadConfig(argv, overrides = {}) {
  const opts = options(argv);
  const file = opts.config ? path.resolve(opts.config) : path.join(DEFAULTS.work, 'config.json');
  const fromFile = fs.existsSync(file) ? JSON.parse(fs.readFileSync(file, 'utf8')) : {};
  const cfg = { ...DEFAULTS, ...fromFile, ...overrides };
  for (const key of ['minutes', 'seed', 'piHost', 'board', 'helpersDir', 'work']) if (opts[key] !== undefined) cfg[key] = typeof DEFAULTS[key] === 'number' ? Number(opts[key]) : opts[key];
  return { cfg, opts };
}

function telemetry(cfg, timeoutMs = 1500) {
  return new Promise((resolve) => {
    const socket = dgram.createSocket('udp4');
    const finish = (value) => { clearTimeout(timer); socket.close(); resolve(value); };
    const timer = setTimeout(() => finish(null), timeoutMs);
    socket.on('message', (m) => { try { finish(JSON.parse(m)); } catch (e) { finish(null); } });
    socket.on('error', () => finish(null));
    socket.send('status', cfg.telemetryPort, cfg.piHost);
  });
}

const loopsWithContent = (t) => ((t.loopers && t.loopers.wraplen) || []).filter((n) => n > 1).length;
const midiEvents = (t) => (t && t.midi && Number(t.midi.events)) || 0;
const buildCommitOf = (t) => (t && t.build ? String(typeof t.build === 'string' ? t.build : t.build.commit || t.build.sha || '') : '').toLowerCase();

async function idleCheck(cfg, seconds) {
  const first = await telemetry(cfg);
  if (!first) return { idle: false, why: 'no telemetry from ' + cfg.piHost };
  await sleep(seconds * 1000);
  const last = await telemetry(cfg);
  if (!last) return { idle: false, why: 'telemetry lost during the idle check' };
  const events = midiEvents(last) - midiEvents(first);
  if (events > 0) return { idle: false, why: events + ' MIDI events in ' + seconds + ' s: the Pi is being played' };
  if (loopsWithContent(last) > 0) return { idle: false, why: loopsWithContent(last) + ' loops hold content: a performance is under way' };
  return { idle: true };
}

function remoteToken(cfg) {
  try {
    const text = cfg.rebootTokenFile ? fs.readFileSync(cfg.rebootTokenFile, 'utf8') : fs.readFileSync(path.join(REPO_DIR, 'config', 'aloop.conf'), 'utf8');
    return (cfg.rebootTokenFile ? text.trim() : (text.match(/^\s*token\s*=\s*(\S+)/m) || [])[1]) || null;
  } catch (e) {
    return null;
  }
}

function sendReboot(cfg) {
  const token = remoteToken(cfg);
  if (!token) return false;
  const socket = dgram.createSocket('udp4');
  socket.send('REBOOT:' + token, cfg.remotePort, cfg.piHost, () => socket.close());
  return true;
}

async function waitForBuild(cfg, build, device) {
  const deadline = Date.now() + cfg.bootTimeoutSeconds * 1000;
  const seen = { telemetry: false, ssh: false, running: null };
  let staleSince = null;
  let rebooted = false;
  while (Date.now() < deadline) {
    const t = await telemetry(cfg);
    const running = await device.binarySha256().catch(() => null);
    seen.telemetry = seen.telemetry || Boolean(t);
    seen.ssh = seen.ssh || running !== null;
    seen.running = running || seen.running;
    const commit = buildCommitOf(t);
    if (t && commit && build.sha.startsWith(commit.slice(0, 12))) return { booted: true, via: 'telemetry build ' + commit.slice(0, 12) };
    if (t && running && build.binarySha256 && running === build.binarySha256) return { booted: true, via: 'sha256 ' + running.slice(0, 12) };
    if (t && running) {
      staleSince = staleSince || Date.now();
      if (cfg.rebootStale && !rebooted && Date.now() - staleSince > cfg.rebootAfterSeconds * 1000) {
        const quiet = await idleCheck(cfg, 10);
        if (!quiet.idle) return { booted: false, deferred: true, why: 'the Pi runs another build and is in use (' + quiet.why + ')' };
        rebooted = sendReboot(cfg);
        staleSince = null;
        say('the Pi still runs another build; REBOOT sent');
      }
    }
    await sleep(Math.min(5000, cfg.bootTimeoutSeconds * 250));
  }
  const waited = cfg.bootTimeoutSeconds + ' s';
  if (!seen.telemetry && !seen.ssh) return { booted: false, deferred: true, why: 'the Pi at ' + cfg.piHost + ' answered neither telemetry nor ssh for ' + waited };
  if (!seen.telemetry && seen.running === build.binarySha256) return { booted: false, broken: true, why: 'the Pi runs the served binary but aloop never answered telemetry in ' + waited };
  if (!seen.ssh) return { booted: false, why: 'the Pi answers telemetry but not ssh as root, so its binary cannot be checked' };
  return { booted: false, why: 'the Pi did not run the served build within ' + waited };
}

function boardOf(model, configured) {
  if (configured && configured !== 'auto') return configured;
  if (/Raspberry Pi 5|Compute Module 5/i.test(model)) return 'pi5';
  if (/Raspberry Pi 4|Compute Module 4|Raspberry Pi 400/i.test(model)) return 'pi4';
  if (/Raspberry Pi 3|Compute Module 3/i.test(model)) return 'pi3';
  if (/Orange ?Pi/i.test(model)) return 'opi-prime';
  return 'unknown';
}

const HELPERS = ['power-sampler', 'pmu-blocks'];

async function helpersFor(cfg, build) {
  if (cfg.helpersDir) return path.resolve(cfg.helpersDir);
  const dir = path.join(cfg.work, 'helpers', build.sha);
  const ready = () => HELPERS.every((name) => fs.existsSync(path.join(dir, name)));
  if (ready()) return dir;
  const why = [];
  for (const find of [() => github.greenRunFor(cfg, build.sha), () => github.newestGreen(cfg)]) {
    const run = await find().catch((e) => { why.push(e.message); return null; });
    if (!run) continue;
    await github.downloadArtifact(cfg, run.id, 'pi-lane-helpers', dir).catch((e) => why.push(e.message));
    if (ready()) return dir;
  }
  throw new Error('no pi-lane-helpers artifact for ' + build.sha.slice(0, 12) + ' or the newest green main run (' + (why.join('; ') || 'no green run') + '); set helpersDir');
}

function jsonLines(sink) {
  return (line) => {
    const text = line.trim();
    if (text.startsWith('PID ')) sink.pid = Number(text.slice(4));
    else if (text.startsWith('{')) { try { sink.rows.push(JSON.parse(text)); } catch (e) {} }
  };
}

function runJam(cfg, seconds, out) {
  const args = [path.join(REPO_DIR, 'tools', 'efficiency', 'pi-jam.js'), '--host=' + cfg.piHost, '--seconds=' + seconds, '--seed=' + cfg.seed, '--out=' + path.join(out, 'telemetry.jsonl'), '--telemetry-port=' + cfg.telemetryPort, '--midi-port=' + cfg.midiPort];
  const child = spawn(process.execPath, args, { stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, PI_TOKEN: remoteToken(cfg) || process.env.PI_TOKEN || '' } });
  const jam = { sent: 0, summary: null, error: '', child };
  let stdout = '';
  child.stdout.on('data', (d) => { stdout += d; });
  child.stderr.on('data', (d) => {
    for (const line of d.toString().split('\n')) {
      const sent = line.match(/^PI_JAM_SENT (\d+)/);
      if (sent) jam.sent = Number(sent[1]);
      else if (line.trim()) jam.error += line.trim() + ' ';
    }
  });
  const limit = setTimeout(() => child.kill('SIGTERM'), (seconds + 120) * 1000);
  jam.done = new Promise((resolve) => child.on('close', (code) => {
    clearTimeout(limit);
    try { jam.summary = JSON.parse(stdout.trim().split('\n').pop()); } catch (e) {}
    resolve(code);
  }));
  return jam;
}

function releaseKeys(cfg) {
  return new Promise((resolve) => {
    const socket = net.connect({ host: cfg.piHost, port: cfg.midiPort }, () => {
      const offs = [];
      for (let note = 48; note <= 72; note++) offs.push(0x81, note, 0);
      const token = remoteToken(cfg);
      socket.end(Buffer.concat([Buffer.from(token ? token + '\n' : ''), Buffer.from(offs)]), resolve);
    });
    socket.setTimeout(5000, () => { socket.destroy(); resolve(); });
    socket.on('error', resolve);
  });
}

function guardRun(cfg, build, jam, eventsAtStart) {
  const guard = { reason: null, excess: 0 };
  const preempt = cfg.lockFile + '.preempt';
  const timer = setInterval(async () => {
    if (guard.reason) return;
    const served = servedBuild(cfg);
    const t = await telemetry(cfg);
    if (fs.existsSync(preempt)) guard.reason = 'preempted by ' + fs.readFileSync(preempt, 'utf8').trim();
    else if (served && identity(served) !== identity(build)) guard.reason = 'superseded during the run by ' + (served.sha || 'an unnamed build').slice(0, 12) + ' binary ' + String(served.binarySha256).slice(0, 12);
    else if (t) {
      const excess = midiEvents(t) - eventsAtStart - jam.sent;
      if (excess > cfg.playedTolerance && guard.excess > cfg.playedTolerance && excess >= guard.excess) guard.reason = 'the Pi was played during the run (' + excess + ' MIDI events beyond the jam)';
      guard.excess = excess;
    }
    if (guard.reason) { say('aborting:', guard.reason); jam.child.kill('SIGTERM'); }
  }, Math.min(5000, Math.max(500, cfg.minutes * 60000 / 4)));
  guard.stop = () => clearInterval(timer);
  return guard;
}

const sortedNumbers = (values) => values.filter(Number.isFinite).sort((a, b) => a - b);
const mean = (values) => values.reduce((a, b) => a + b, 0) / values.length;

function summariseSampler(rows) {
  const lines = rows.filter((r) => Number.isFinite(r.t) && !r.total);
  const temps = sortedNumbers(lines.map((r) => r.temp_c));
  const mhz = sortedNumbers(lines.map((r) => r.arm_mhz));
  const flagged = lines.filter((r) => typeof r.throttled === 'string');
  const throttled = flagged.reduce((bits, r) => bits | parseInt(r.throttled, 16), 0);
  const coreMv = sortedNumbers(lines.map((r) => r.core_mv));
  const ext5v = sortedNumbers(lines.map((r) => r.ext5v_v));
  return {
    seconds: lines.length,
    coreV: coreMv.length ? { min: coreMv[0] / 1000, mean: mean(coreMv) / 1000, max: coreMv[coreMv.length - 1] / 1000 } : null,
    tempC: temps.length ? { mean: mean(temps), max: temps[temps.length - 1] } : null,
    armMhz: mhz.length ? { min: mhz[0], mean: mean(mhz) } : null,
    throttledNow: flagged.length ? '0x' + throttled.toString(16) : null,
    ext5vMin: ext5v.length ? ext5v[0] : null,
  };
}

async function scarlettRoundTrip(cfg, out) {
  if (!(cfg.scarlett && cfg.scarlett.probeSeconds > 0)) return null;
  const dir = path.join(out, 'scarlett');
  const args = [path.join(REPO_DIR, 'tools', 'audio', 'scarlett-session.cjs'), '--out=' + dir, '--host=' + cfg.piHost, '--cycles=0', '--probe=' + cfg.scarlett.probeSeconds];
  if (cfg.scarlett.target) args.push('--target=' + cfg.scarlett.target);
  const session = await runToEnd(process.execPath, args, (cfg.scarlett.probeSeconds + 90) * 1000);
  if (session.code !== 0) return { error: 'scarlett session: ' + session.out.trim().split('\n').pop() };
  const analysis = await runToEnd(cfg.python, ['-I', path.join(REPO_DIR, 'tools', 'audio', 'scarlett-analyze.py'), dir], 120000);
  try {
    const phase = JSON.parse(analysis.out).probe_latency_by_phase[0];
    return phase ? { medianMs: phase.median_ms, madMs: phase.mad_ms, probes: phase.n } : { error: 'no probe was 12 dB over the floor' };
  } catch (e) {
    return { error: 'scarlett analysis unreadable' };
  }
}

function runToEnd(command, args, timeoutMs) {
  return new Promise((resolve) => {
    const child = spawn(command, args, { stdio: ['ignore', 'pipe', 'pipe'] });
    let out = '';
    child.stdout.on('data', (d) => { out += d; });
    child.stderr.on('data', (d) => { out += d; });
    const limit = setTimeout(() => child.kill('SIGTERM'), timeoutMs);
    child.on('error', (e) => { clearTimeout(limit); resolve({ code: -1, out: e.message }); });
    child.on('close', (code) => { clearTimeout(limit); resolve({ code, out }); });
  });
}

function pmuTargets(layout) {
  const targets = [{ role: 'audio', core: layout.homeFxCore }];
  if (layout.userFxCore !== null && layout.userFxCore !== layout.homeFxCore) targets.push({ role: 'synth_worker', core: layout.userFxCore });
  return targets;
}

async function measure(cfg, build, device, run = {}) {
  const out = path.join(cfg.work, 'runs', build.sha.slice(0, 12) + '-' + new Date().toISOString().replace(/[:.]/g, '-'));
  fs.mkdirSync(out, { recursive: true });
  const seconds = Math.max(1, Math.round(cfg.minutes * 60));
  const result = { sha: build.sha, lv2Sha: build.lv2Sha, startedAt: new Date().toISOString(), seed: cfg.seed, seconds, out };
  result.model = await device.model().catch(() => null);
  result.board = boardOf(result.model || '', cfg.board);
  const boot = await waitForBuild(cfg, build, device);
  if (boot.deferred) return { ...result, deferred: boot.why };
  if (boot.broken) return { ...result, broken: boot.why };
  if (!boot.booted) return { ...result, aborted: boot.why };
  result.booted = boot.via;
  result.model = result.model || (await device.model());
  result.board = boardOf(result.model, cfg.board);
  const quiet = await idleCheck(cfg, cfg.idleSeconds);
  if (!quiet.idle) return { ...result, deferred: quiet.why };
  const layout = await device.aloopConfig();
  const pid = await device.aloopPid();
  if (!pid) return { ...result, aborted: 'aloop is not running on the Pi' };
  await device.install(await helpersFor(cfg, build));
  const governorBefore = await device.governor();
  const sampler = { rows: [], pid: null };
  const counters = pmuTargets(layout).map((target) => ({ ...target, rows: [], pid: null }));
  const live = { jam: null };
  const forget = onCleanup(async () => {
    if (live.jam) live.jam.child.kill('SIGTERM');
    await Promise.all([sampler, ...counters].map((h) => device.kill(h.pid)));
    if (run.governor && governorBefore) await device.setGovernor(governorBefore);
  });
  result.governor = run.governor ? await device.setGovernor(run.governor) : governorBefore;
  const helperLimit = (seconds + 90) * 1000;
  try {
    const helpers = [device.runHelper('power-sampler', [String(seconds + 2), '1', '--json'], jsonLines(sampler), helperLimit)];
    for (const c of counters) {
      const args = ['--pid=' + pid, '--seconds=' + seconds, '--rate=' + layout.rate, '--block=' + layout.block, '--json', '--report-every=60'];
      if (c.core !== null && c.core !== undefined) args.push('--core=' + c.core);
      helpers.push(device.runHelper('pmu-blocks', args, jsonLines(c), helperLimit));
    }
    const eventsAtStart = midiEvents(await telemetry(cfg));
    const jam = runJam(cfg, seconds, out);
    live.jam = jam;
    const guard = guardRun(cfg, build, jam, eventsAtStart);
    const jamCode = await jam.done;
    guard.stop();
    if (guard.reason) {
      await releaseKeys(cfg);
      Object.assign(result, { aborted: guard.reason, abortedBy: 'guard' });
    } else if (jamCode !== 0 || !jam.summary) {
      Object.assign(result, { aborted: 'the jam failed: ' + (jam.error || 'exit ' + jamCode).trim(), abortedBy: 'jam' });
    }
    if (result.aborted) await Promise.all([sampler, ...counters].map((h) => device.kill(h.pid)));
    await Promise.all(helpers.map((h) => h.catch((e) => ({ error: e.message }))));
    result.jam = jam.summary;
    const pidAfter = await device.aloopPid();
    if (pidAfter !== pid) result.restarted = 'aloop restarted during the run (pid ' + pid + ' then ' + pidAfter + ')';
  } finally {
    forget();
    if (run.governor && governorBefore) await device.setGovernor(governorBefore).catch(() => {});
  }
  Object.assign(result, summariseSampler(sampler.rows));
  result.pmu = {};
  const seenTids = new Set();
  for (const c of counters) {
    const summary = c.rows.find((r) => r.mode);
    if (summary && summary.mode !== 'none' && !seenTids.has(summary.tid)) { seenTids.add(summary.tid); result.pmu[c.role] = summary; }
    else result.pmu[c.role] = summary && summary.mode === 'none' ? { unmeasured: summary.error } : null;
  }
  result.xruns = result.jam ? result.jam.xruns : null;
  result.roundTrip = { alsaFrames: result.jam ? result.jam.round_trip_frames : null, scarlett: result.aborted ? null : await scarlettRoundTrip(cfg, out) };
  fs.writeFileSync(path.join(out, 'result.json'), JSON.stringify(result, null, 1));
  return result;
}

function readings(result) {
  const audio = (result.pmu && result.pmu.audio) || {};
  return {
    governor: result.governor || null,
    arm_mhz_mean: result.armMhz ? Math.round(result.armMhz.mean) : null,
    core_v_mean: result.coreV ? Number(result.coreV.mean.toFixed(3)) : null,
    ext5v_min: result.ext5vMin === undefined ? null : result.ext5vMin,
    temp_c_max: result.tempC ? result.tempC.max : null,
    audio_blocks_per_s: Number.isFinite(audio.blocks_per_s) ? audio.blocks_per_s : null,
    audio_cycles_per_s: Number.isFinite(audio.cycles_per_s) ? audio.cycles_per_s : null,
    audio_cycles_per_block: audio.cycles || null,
    audio_instructions_per_block: audio.instructions || null,
    audio_l2_refills_per_block: audio.l2_refills || null,
  };
}

const kilo = (n) => (n >= 10000 ? (n / 1000).toFixed(1) + 'k' : String(n));

function statusFor(result, cfg) {
  const parts = [];
  const audio = result.pmu && result.pmu.audio;
  parts.push(audio && audio.cycles ? kilo(audio.cycles.p99) + ' cyc/blk p99' : 'cycles NOT_MEASURED');
  parts.push(result.armMhz ? Math.round(result.armMhz.mean) + ' MHz' : 'MHz NOT_MEASURED');
  parts.push(result.coreV ? result.coreV.mean.toFixed(2) + ' V core' : 'V NOT_MEASURED');
  parts.push(result.tempC ? result.tempC.max.toFixed(1) + ' C max' : 'C NOT_MEASURED');
  parts.push(Number.isFinite(result.xruns) ? result.xruns + ' xruns' : 'xruns NOT_MEASURED');
  const scarlett = result.roundTrip && result.roundTrip.scarlett;
  const alsa = result.roundTrip && result.roundTrip.alsaFrames;
  if (scarlett && Number.isFinite(scarlett.medianMs)) parts.push('rt ' + scarlett.medianMs.toFixed(2) + ' ms scarlett');
  else if (alsa && Number.isFinite(alsa[1])) parts.push('rt ' + alsa[1] + ' fr alsa p50');
  else parts.push('rt NOT_MEASURED');
  const throttled = result.throttledNow ? parseInt(result.throttledNow, 16) & NOW_THROTTLE_BITS : 0;
  if (result.broken) return { state: 'failure', description: result.broken.slice(0, 140), context: 'pi-lane/' + (result.board || 'unknown') };
  if (result.restarted && result.abortedBy === 'jam') return { state: 'failure', description: (result.restarted + ' and ' + result.aborted).slice(0, 140), context: 'pi-lane/' + (result.board || 'unknown') };
  const state = result.aborted ? 'error' : result.restarted || (Number.isFinite(result.xruns) && result.xruns > cfg.thresholds.xruns) || throttled ? 'failure' : 'success';
  const description = (result.aborted ? 'aborted: ' + result.aborted : (result.restarted ? result.restarted + ', ' : '') + parts.join(', ')).slice(0, 140);
  return { state, description, context: 'pi-lane/' + (result.board || 'unknown') };
}

function readState(cfg) {
  try { return { measured: {}, retries: {}, ...JSON.parse(fs.readFileSync(path.join(cfg.work, 'state.json'), 'utf8')) }; } catch (e) { return { measured: {}, retries: {} }; }
}

function writeState(cfg, state) {
  fs.mkdirSync(cfg.work, { recursive: true });
  fs.writeFileSync(path.join(cfg.work, 'state.json'), JSON.stringify(state, null, 1));
}

async function supersededBy(cfg, build) {
  if (build.pinned || !build.followsGreen) return null;
  try {
    const [newest, served] = await Promise.all([github.newestGreen(cfg), github.greenRunFor(cfg, build.sha)]);
    return newest && newest.sha !== build.sha && (!served || newest.createdAt > served.createdAt) ? newest.sha : null;
  } catch (e) {
    return null;
  }
}

async function laneRun(cfg, build, run = {}) {
  if (!run.now) {
    const newer = await supersededBy(cfg, build);
    if (newer) return { skipped: 'superseded by green ' + newer.slice(0, 12) };
  }
  const got = lock.take(LANE_HOLDER, cfg.minutes + 30, { file: cfg.lockFile });
  if (!got.ok) return { deferred: 'the Pi lock is held by ' + got.holder.holder + ' until ' + new Date(got.holder.until).toISOString() };
  const device = run.device || new SshDevice(cfg);
  const unlock = onCleanup(() => lock.release(LANE_HOLDER, { file: cfg.lockFile }));
  let result;
  try {
    result = await measure(cfg, build, device, run);
  } catch (e) {
    result = { sha: build.sha, aborted: 'lane error: ' + e.message };
  } finally {
    unlock();
    if (!run.device) device.close();
    lock.release(LANE_HOLDER, { file: cfg.lockFile });
    fs.rmSync(cfg.lockFile + '.preempt', { force: true });
  }
  if (result.deferred) return result;
  result.retry = Boolean(result.aborted && /was played|preempted by/.test(result.aborted));
  const status = statusFor(result, cfg);
  result.status = status;
  if (run.print) {
    console.log(JSON.stringify({ sha: build.sha, repo: cfg.repo, ...status, ...readings(result), run: result.out || null }));
    result.posted = 'printed';
  } else {
    const posted = await github.postStatus(cfg, build.sha, status).catch((e) => ({ ok: false, message: e.message }));
    result.posted = posted.ok ? 'posted' : 'not posted: HTTP ' + posted.status + ' ' + (posted.message || '');
  }
  fs.mkdirSync(cfg.work, { recursive: true });
  fs.appendFileSync(path.join(cfg.work, 'history.jsonl'), JSON.stringify({ sha: build.sha, at: new Date().toISOString(), status, posted: result.posted, out: result.out }) + '\n');
  say(build.sha.slice(0, 12), status.context, status.state, status.description, '(' + result.posted + ')');
  return result;
}

async function watch(cfg, run = {}) {
  const state = readState(cfg);
  let seen = null;
  let seenSince = 0;
  while (!(run.stopWhen && run.stopWhen())) {
    const build = servedBuild(cfg);
    const key = build && identity(build) + '@' + cfg.piHost;
    if (build && identity(build) !== identity(seen)) {
      seen = build;
      seenSince = Date.now();
      if (build.sha) say('served', build.sha.slice(0, 12), 'binary', String(build.binarySha256).slice(0, 12), 'named by', build.source);
      else say('served binary', build.binarySha256.slice(0, 12), 'names no commit: write', path.join(cfg.servedRoot, SERVED_RECORD), '{"commit":"<sha>"} or run once --sha=<commit>');
    } else if (build && build.sha && !state.measured[key] && Date.now() - seenSince >= cfg.settleSeconds * 1000) {
      const outcome = await laneRun(cfg, build, run);
      const retries = (state.retries[key] || 0) + 1;
      if (outcome.deferred) say('deferred:', outcome.deferred);
      else if (outcome.retry && retries <= cfg.maxRetries) {
        state.retries[key] = retries;
        writeState(cfg, state);
        say('will measure', build.sha.slice(0, 12), 'again once the Pi is idle (' + retries + '/' + cfg.maxRetries + ')');
      } else {
        state.measured[key] = { at: new Date().toISOString(), outcome: outcome.skipped || (outcome.status && outcome.status.state) };
        writeState(cfg, state);
        if (outcome.skipped) say('skipped', build.sha.slice(0, 12) + ':', outcome.skipped);
      }
    }
    await sleep(cfg.pollSeconds * 1000);
  }
}

module.exports = { stopOnSignals, DEFAULTS, loadConfig, telemetry, idleCheck, measure, statusFor, readings, summariseSampler, laneRun, watch, boardOf, helpersFor, jsonLines };

function hostReady() {
  for (const name of ['ssh2', 'extract-zip']) {
    try { require.resolve(name); } catch (e) { return name + ' is not installed on this host: run npm ci in ' + REPO_DIR; }
  }
  return null;
}

if (require.main === module) {
  const verb = process.argv[2];
  const { cfg, opts } = loadConfig(process.argv.slice(3));
  const notReady = verb === 'watch' || verb === 'once' ? hostReady() : null;
  if (notReady) { console.error(notReady); process.exit(2); }
  stopOnSignals();
  const usage = 'usage: node tools/pi-lane/lane.js watch | once [--sha=<served sha>] [--governor=<name>] [--print] | dry-run  [--config=<json>] [--minutes=N] [--seed=N] [--piHost=<ip>] [--board=pi3|pi4|pi5] [--helpersDir=<dir>]';
  if (verb === 'watch') {
    watch(cfg, { print: Boolean(opts.print) });
  } else if (verb === 'once') {
    if (opts.sha && !/^[0-9a-f]{40}$/i.test(String(opts.sha))) { console.error('--sha takes the full 40-hex commit'); process.exit(2); }
    const build = servedBuild({ ...cfg, servedSha: opts.sha });
    if (!build) { console.error('nothing is served: no aloop.apkovl.tar.gz in ' + cfg.servedRoot + ' and no ' + cfg.servedShaFile); process.exit(2); }
    if (!build.sha) { console.error('the served binary ' + build.binarySha256.slice(0, 12) + ' names no commit: pass --sha=<commit> or write ' + path.join(cfg.servedRoot, SERVED_RECORD)); process.exit(2); }
    if (opts.sha && build.sha !== String(opts.sha).toLowerCase()) { console.error(build.source + ' says ' + build.sha + ' is served, not ' + opts.sha); process.exit(2); }
    laneRun(cfg, build, { now: true, print: Boolean(opts.print), governor: opts.governor }).then((r) => process.exit(r.deferred || r.aborted ? 1 : 0));
  } else if (verb === 'dry-run') {
    require('./dry-run').main(opts).then((ok) => process.exit(ok ? 0 : 1));
  } else {
    console.error(usage);
    process.exit(2);
  }
}
