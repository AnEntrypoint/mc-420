'use strict';
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const lane = require('./lane');
const lock = require('./lock');
const { servedBuild, tarOf } = require('./served');
const { SshDevice } = require('./device');
const { startFakePi, startFakeGitHub, startFakeSsh, zipOf } = require('./fake-pi');

const HELPERS = ['power-sampler', 'pmu-blocks'];
const PI_PASSWORD = 'dry-run-pi-password';

function canRequire(name) {
  try {
    require.resolve(name);
    return true;
  } catch (e) {
    return false;
  }
}

const sameFile = (a, b) => fs.existsSync(a) && fs.existsSync(b) && fs.readFileSync(a).equals(fs.readFileSync(b));

const TOKEN = 'dry-run-token';
const shaOf = (text) => crypto.createHash('sha1').update(text).digest('hex');
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function serve(work, sha) {
  const binary = Buffer.from('fake aloop built from ' + sha);
  fs.mkdirSync(path.join(work, 'served'), { recursive: true });
  fs.writeFileSync(path.join(work, 'served', 'aloop.apkovl.tar.gz'), tarOf([['./etc/aloop.conf', Buffer.from('block_size = 64\n')], ['./opt/aloop/aloop', binary]]));
  fs.writeFileSync(path.join(work, '.netboot-update-sha'), sha + ':' + sha);
  return crypto.createHash('sha256').update(binary).digest('hex');
}

function serveRoot(root, sha, { record = null, buildRecord = false } = {}) {
  const binary = Buffer.from('fake aloop for ' + sha + ' at ' + Date.now() + Math.random());
  const entries = [['./opt/aloop/aloop', binary]];
  if (buildRecord) entries.push(['./opt/aloop/aloop.build', Buffer.from(JSON.stringify({ commit: sha, aloop_sha256: 'x' }))]);
  fs.mkdirSync(root, { recursive: true });
  fs.writeFileSync(path.join(root, 'aloop.apkovl.tar.gz'), tarOf(entries));
  if (record) fs.writeFileSync(path.join(root, 'aloop.served'), JSON.stringify({ commit: sha }) + '\n');
  else fs.rmSync(path.join(root, 'aloop.served'), { force: true });
  return crypto.createHash('sha256').update(binary).digest('hex');
}

function hostHelpers(work) {
  const out = path.join(work, 'host-helpers');
  execFileSync('sh', [path.join(__dirname, 'build-helpers.sh'), out], { env: { ...process.env, PI_LANE_LINK: '' }, stdio: 'ignore', timeout: 120000 });
  const sampler = execFileSync(path.join(out, 'power-sampler'), ['2', '1', '--json'], { timeout: 20000 }).toString().trim().split('\n').map((l) => JSON.parse(l));
  let pmuText;
  try {
    pmuText = execFileSync(path.join(out, 'pmu-blocks'), ['--pid=' + process.pid, '--seconds=1', '--json'], { timeout: 20000 }).toString();
  } catch (e) {
    pmuText = String(e.stdout || '');
  }
  const pmu = JSON.parse(pmuText.trim().split('\n').pop());
  return { sampler: lane.summariseSampler(sampler), rows: sampler, pmu, dir: out };
}

async function artifactScenario(check, hub, cfg, helpersOut) {
  if (!canRequire('extract-zip')) return console.log('SKIP helpers from the pi-lane-helpers artifact: extract-zip is not installed here (npm ci installs it on the netboot host)');
  hub.artifacts['pi-lane-helpers'] = zipOf(HELPERS.map((name) => [name, fs.readFileSync(path.join(helpersOut, name))]));
  const build = servedBuild(cfg);
  const fetched = await lane.helpersFor({ ...cfg, helpersDir: null }, build).catch((e) => e.message);
  const same = typeof fetched === 'string' && HELPERS.every((name) => sameFile(path.join(fetched, name), path.join(helpersOut, name)));
  check("the helpers come from the served commit's pi-lane-helpers artifact, with the token on the API call and not on the signed redirect", same && hub.downloads === 1 && hub.leakedToken === 0, String(fetched));
}

async function sshScenario(check, work, helpersOut) {
  if (!canRequire('ssh2')) return console.log('SKIP the ssh device: ssh2 is not installed here (npm ci installs it on the netboot host)');
  const savedFile = process.env.ALOOP_PI_PASSWORD_FILE;
  const passFile = path.join(work, 'pi.pass');
  fs.writeFileSync(passFile, PI_PASSWORD + '\n', { mode: 0o600 });
  process.env.ALOOP_PI_PASSWORD_FILE = passFile;
  const ssh = await startFakeSsh({ password: PI_PASSWORD });
  const remoteDir = path.join(work, 'remote');
  const device = new SshDevice({ piHost: '127.0.0.1', sshPort: ssh.port, helperCore: 0, remoteDir });
  try {
    await device.install(helpersOut);
    const installed = HELPERS.every((name) => sameFile(path.join(remoteDir, name), path.join(helpersOut, name)) && (fs.statSync(path.join(remoteDir, name)).mode & 0o777) === 0o755);
    const sink = { rows: [], pid: null };
    const parse = lane.jsonLines(sink);
    const started = Date.now();
    let stopping = null;
    await device.runHelper('power-sampler', ['60', '1', '--json'], (line) => {
      parse(line);
      if (sink.rows.length === 2 && !stopping) stopping = device.kill(sink.pid);
    }, 30000);
    await stopping;
    const seconds = (Date.now() - started) / 1000;
    check('the ssh device logs in with the mode-600 password file, installs the helpers by sftp, streams their JSON and stops them by PID', installed && sink.pid > 1 && sink.rows.length >= 2 && seconds < 15 && ssh.logins === 1 && !ssh.commands.some((c) => c.includes(PI_PASSWORD)), 'pid ' + sink.pid + ', ' + sink.rows.length + ' rows, stopped after ' + seconds.toFixed(1) + ' s, ' + ssh.commands.length + ' commands');
    let refused = '';
    try { device.runHelper('power-sampler', ['1;reboot']); } catch (e) { refused = e.message; }
    check('the ssh device refuses a helper argument that is not a plain token', /refusing/.test(refused), refused);
    const shipped = await startFakeSsh({ password: 'mc420' });
    const fresh = new SshDevice({ piHost: '127.0.0.1', sshPort: shipped.port, remoteDir });
    const entered = await fresh.exec('true').then(() => 'logged in', (e) => e.message);
    fresh.close();
    shipped.stop();
    check('a device that still has the password it came with is reached too', entered === 'logged in' && shipped.refused === 1, entered);
    fs.writeFileSync(passFile, 'wrong\n', { mode: 0o600 });
    const wrong = await new SshDevice({ piHost: '127.0.0.1', sshPort: ssh.port, remoteDir }).exec('true').then(() => 'logged in', (e) => e.message);
    fs.chmodSync(passFile, 0o644);
    const open = await new SshDevice({ piHost: '127.0.0.1', sshPort: ssh.port, remoteDir }).exec('true').then(() => 'logged in', (e) => e.message);
    check('a wrong password is refused and a password file readable by others is never sent', /authentication/i.test(wrong) && /mode 600/.test(open) && ssh.refused === 2, wrong + ' / ' + open);
  } finally {
    device.close();
    ssh.stop();
    if (savedFile === undefined) delete process.env.ALOOP_PI_PASSWORD_FILE;
    else process.env.ALOOP_PI_PASSWORD_FILE = savedFile;
  }
}

async function main(opts) {
  const work = path.resolve(opts.work || path.join(lane.DEFAULTS.work, 'dry-run'));
  fs.rmSync(work, { recursive: true, force: true });
  fs.mkdirSync(work, { recursive: true });
  const savedToken = process.env.PI_LANE_TOKEN;
  process.env.PI_LANE_TOKEN = TOKEN;
  const hub = await startFakeGitHub({ token: TOKEN });
  const fakes = [];
  const outcomes = [];
  const check = (name, ok, detail) => {
    outcomes.push(ok);
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ' -- ' + detail : ''));
  };
  const config = (pi, extra = {}) => ({
    ...lane.DEFAULTS, repo: 'AnEntrypoint/mc-420', apiBase: 'http://127.0.0.1:' + hub.port, workflows: ['pipeline.yml'], piHost: '127.0.0.1',
    telemetryPort: pi.telemetryPort, midiPort: pi.midiPort, servedRoot: path.join(work, 'served'), servedShaFile: path.join(work, '.netboot-update-sha'),
    work, lockFile: path.join(work, 'locks', 'mc-420-pi.lock'), helpersDir: work, minutes: 0.05, idleSeconds: 0.5, settleSeconds: 0.6, pollSeconds: 0.2,
    bootTimeoutSeconds: 5, rebootStale: false, ...extra,
  });
  const fakePi = async (board, sha) => {
    const pi = await startFakePi({ board, servedHash: serve(work, sha) });
    fakes.push(pi);
    hub.newest = sha;
    hub.servedCreated[sha] = Date.now();
    return pi;
  };
  let helpersOut = null;
  try {
    try {
      const host = hostHelpers(work);
      helpersOut = host.dir;
      check('power-sampler and pmu-blocks build on this host and their JSON parses, with no watts anywhere', host.sampler.seconds === 2 && host.sampler.coreV === null && host.rows.every((r) => !Object.keys(r).some((k) => /watt/.test(k))) && typeof host.pmu.mode === 'string', 'sampler ' + host.sampler.seconds + ' s, keys ' + Object.keys(host.rows[0]).join(' ') + ', pmu mode ' + host.pmu.mode);
    } catch (e) {
      check('power-sampler and pmu-blocks build on this host and their JSON parses', false, e.message);
    }

    const a = shaOf('a');
    const pi5 = await fakePi('pi5', a);
    const cfg5 = config(pi5);
    lock.take('performance', 5, { file: cfg5.lockFile, pid: process.pid });
    const held = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    lock.release('performance', { file: cfg5.lockFile });
    check('a held performance lock defers the lane', /held by performance/.test(held.deferred || '') && hub.statuses.length === 0, held.deferred);

    hub.newest = shaOf('c');
    hub.servedCreated[hub.newest] = Date.now() + 1000;
    const superseded = await lane.laneRun(cfg5, servedBuild(cfg5), { device: pi5.device });
    check('a served build with a newer green build behind it is skipped', /superseded/.test(superseded.skipped || ''), superseded.skipped);

    hub.newest = a;
    const b = shaOf('b');
    const started = Date.now();
    setTimeout(() => { pi5.servedHash = serve(work, b); hub.newest = b; hub.servedCreated[b] = Date.now(); }, 250);
    await lane.watch(cfg5, { device: pi5.device, stopWhen: () => hub.statuses.length > 0 || Date.now() - started > 60000 });
    const burst = hub.statuses[0] || {};
    check('only the newest commit of a burst is measured', hub.statuses.length === 1 && burst.sha === b, hub.statuses.map((s) => s.sha.slice(0, 7) + ' ' + s.state).join(', '));
    check('the jam opens the MIDI port with the [remote] token line read from the device, as a Wi-Fi link requires', pi5.tokens.length > 0 && pi5.tokens.every((t) => t === pi5.remoteToken), pi5.tokens.length + ' connections');
    check('pi5 status carries cycles per block, clock, core voltage, temperature, xruns and round trip', burst.context === 'pi-lane/pi5' && burst.state === 'success' && /^18\.2k cyc\/blk p99, 2400 MHz, 0\.88 V core, 5\d\.\d C max, 0 xruns, rt 320 fr alsa p50$/.test(burst.description), burst.description);

    const powersave = lane.readings(await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device, governor: 'powersave' }));
    const restored = pi5.governor;
    const usual = lane.readings(await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device }));
    const pair = (r) => r.governor + ' ' + r.arm_mhz_mean + ' MHz ' + r.audio_cycles_per_s + ' cyc/s at ' + r.audio_blocks_per_s + ' blk/s';
    check('red check logic: powersave reads a lower arm clock and fewer audio-thread cycles per second at the same blocks per second than the image default (performance), and the governor is restored', powersave.governor === 'powersave' && usual.governor === 'performance' && restored === 'performance' && powersave.arm_mhz_mean < usual.arm_mhz_mean && powersave.audio_cycles_per_s < usual.audio_cycles_per_s && powersave.audio_blocks_per_s === usual.audio_blocks_per_s, pair(powersave) + ' vs ' + pair(usual));
    check('the Pi 5 run records EXT5V and every block counter', usual.ext5v_min === 5.11 && usual.core_v_mean === 0.88 && usual.audio_instructions_per_block && usual.audio_l2_refills_per_block, 'EXT5V ' + usual.ext5v_min + ' V');

    setTimeout(() => pi5.startPlaying(40), 1000);
    const played = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    clearInterval(pi5.playing);
    check('a player during the run aborts it with an error status, stops the helpers and asks for a later retry', played.status.state === 'error' && /was played/.test(played.status.description) && pi5.killed.length >= 2 && played.retry === true, played.status.description);

    const before = hub.statuses.length;
    const printed = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device, print: true });
    check('--print shows the status and posts nothing', printed.posted === 'printed' && hub.statuses.length === before, printed.status.description);

    pi5.loops = 3;
    const busy = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    pi5.loops = 0;
    check('loops holding content defer the lane (a performance is under way)', /loops hold content/.test(busy.deferred || ''), busy.deferred);

    setTimeout(() => lock.preempt('performance', 5, { file: cfg5.lockFile, waitSeconds: 20 }), 900);
    const preempted = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    const holder = lock.holderOf(cfg5.lockFile);
    await sleep(1500);
    const holderAfter = lock.holderOf(cfg5.lockFile);
    check('a performance preempts a running lane, which aborts and hands over the lock', /preempted by performance/.test(preempted.status.description) && (holder || holderAfter || {}).holder === 'performance', preempted.status.description);
    lock.release('performance', { file: cfg5.lockFile });

    process.env.PI_LANE_TOKEN = 'not-the-token';
    const refused = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    process.env.PI_LANE_TOKEN = TOKEN;
    check('the token travels in the Authorization header from the environment; a wrong one is refused and reported', /not posted: HTTP 401/.test(refused.posted) && hub.unauthorised === 1, refused.posted);

    pi5.onMidi = () => { pi5.restartAt = Math.min(pi5.restartAt, Date.now()); };
    const restarted = await lane.laneRun(cfg5, servedBuild(cfg5), { now: true, device: pi5.device });
    pi5.onMidi = null;
    pi5.restartAt = Infinity;
    check('aloop restarting during the run fails the status', restarted.status.state === 'failure' && /^aloop restarted during the run/.test(restarted.status.description), restarted.status.description);

    pi5.offline = true;
    const offline = await lane.laneRun(config(pi5, { bootTimeoutSeconds: 1 }), servedBuild(cfg5), { now: true, device: pi5.device });
    pi5.offline = false;
    check('a Pi that answers neither telemetry nor ssh defers the lane and posts nothing', /answered neither telemetry nor ssh/.test(offline.deferred || '') && !offline.status, offline.deferred);

    pi5.silent = true;
    const silent = await lane.laneRun(config(pi5, { bootTimeoutSeconds: 1 }), servedBuild(cfg5), { now: true, device: pi5.device });
    pi5.silent = false;
    check('a served binary that runs but never answers telemetry fails the status', silent.status && silent.status.state === 'failure' && /never answered telemetry/.test(silent.status.description), silent.status && silent.status.description);

    pi5.bootAt = Infinity;
    const stale = await lane.laneRun(config(pi5, { bootTimeoutSeconds: 1 }), servedBuild(cfg5), { now: true, device: pi5.device });
    check('a Pi that never runs the served build gets an error status', stale.status.state === 'error' && /did not run the served build/.test(stale.status.description), stale.status.description);

    const pi4 = await fakePi('pi4', shaOf('d'));
    pi4.onMidi = () => { pi4.xruns = 2; };
    const xrunning = await lane.laneRun(config(pi4), servedBuild(config(pi4)), { now: true, device: pi4.device });
    pi4.onMidi = null;
    pi4.xruns = 0;
    check('xruns during the run fail the status', xrunning.status.state === 'failure' && /, 2 xruns,/.test(xrunning.status.description), xrunning.status.description);

    const bare = await lane.laneRun(config(pi4), servedBuild(config(pi4)), { now: true, device: pi4.device });
    check('pi4 reports cycles, clock, core voltage and temperature, and has no EXT5V', bare.status.context === 'pi-lane/pi4' && /^18\.2k cyc\/blk p99, 1800 MHz, 0\.88 V core, 5\d\.\d C max, 0 xruns/.test(bare.status.description) && lane.readings(bare).ext5v_min === null, bare.status.description);

    const pi3 = await fakePi('pi3', shaOf('e'));
    const pi3run = await lane.laneRun(config(pi3), servedBuild(config(pi3)), { now: true, device: pi3.device });
    check('pi3 reports cycles, clock, core voltage and temperature', pi3run.status.context === 'pi-lane/pi3' && /^18\.2k cyc\/blk p99, 1400 MHz, 0\.88 V core, 5\d\.\d C max/.test(pi3run.status.description), pi3run.status.description);

    const root = path.join(work, 'linux-served', 'aloop-netboot-pi4');
    const linux = (pi, extra) => config(pi, { servedRoot: root, servedShaFile: path.join(work, 'linux-served', '.netboot-update-sha'), ...extra });
    const f = shaOf('f');
    const piL = await startFakePi({ board: 'pi4', servedHash: serveRoot(root, f, { record: true }) });
    fakes.push(piL);
    hub.newest = shaOf('newer green that this server does not follow');
    const byRecord = servedBuild(linux(piL));
    const recorded = await lane.laneRun(linux(piL), byRecord, { device: piL.device });
    check('a serve-netboot.sh root named by its aloop.served record is measured on that commit, with no green-run skip', byRecord.sha === f && !byRecord.followsGreen && recorded.status && recorded.status.state === 'success' && hub.statuses[hub.statuses.length - 1].sha === f, byRecord.source + ' -> ' + (recorded.status ? recorded.status.description : recorded.skipped));

    piL.servedHash = serveRoot(root, f, { buildRecord: true });
    const byBuild = servedBuild(linux(piL));
    check('a root whose apkovl carries opt/aloop/aloop.build is named by its commit', byBuild.sha === f && /aloop\.build/.test(byBuild.source), byBuild.source);

    piL.servedHash = serveRoot(root, f);
    const unnamed = servedBuild(linux(piL));
    const named = servedBuild({ ...linux(piL), servedSha: f });
    const posted = hub.statuses.length;
    const watchStarted = Date.now();
    await lane.watch(linux(piL, { work: path.join(work, 'unnamed') }), { device: piL.device, stopWhen: () => Date.now() - watchStarted > 2000 });
    check('a root that names no commit is never measured unless once --sha names it', unnamed.sha === null && unnamed.binarySha256 === piL.servedHash && named.sha === f && named.source === '--sha' && hub.statuses.length === posted, 'binary ' + unnamed.binarySha256.slice(0, 12));

    serveRoot(root, f, { record: true });
    piL.servedHash = servedBuild(linux(piL)).binarySha256;
    piL.onMidi = () => { if (!piL.reserved) { piL.reserved = true; serveRoot(root, f, { record: true }); } };
    const replaced = await lane.laneRun(linux(piL), servedBuild(linux(piL)), { now: true, device: piL.device });
    piL.onMidi = null;
    check('a new binary served during the run aborts it', replaced.status.state === 'error' && /superseded during the run/.test(replaced.status.description) && !replaced.retry, replaced.status.description);

    check('no posted status carries a watts field', hub.statuses.length > 0 && hub.statuses.every((s) => !/\bW\b|watt/i.test(s.description)), hub.statuses.length + ' statuses');

    if (helpersOut) {
      await artifactScenario(check, hub, config(pi3), helpersOut);
      await sshScenario(check, work, helpersOut);
    }
  } finally {
    fakes.forEach((pi) => pi.stop());
    hub.stop();
    if (savedToken === undefined) delete process.env.PI_LANE_TOKEN;
    else process.env.PI_LANE_TOKEN = savedToken;
  }
  const passed = outcomes.filter(Boolean).length;
  console.log('PI_LANE_DRY_RUN ' + (passed === outcomes.length ? 'PASS' : 'FAIL') + ' ' + passed + '/' + outcomes.length);
  return passed === outcomes.length;
}

module.exports = { main };
