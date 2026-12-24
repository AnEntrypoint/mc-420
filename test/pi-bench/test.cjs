const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawn, spawnSync } = require('child_process');

const folder = process.env.BENCH_FOLDER || fs.mkdtempSync(path.join(os.tmpdir(), 'pi-bench-'));
if (!process.env.BENCH_FOLDER) {
  for (const name of ['pw-cli', 'pw-record']) fs.writeFileSync(path.join(folder, name), '#!/bin/sh\nexec "' + process.execPath + '" "' + path.join(__dirname, 'sound-card.cjs') + '" "$@"\n', { mode: 0o755 });
  fs.writeFileSync(path.join(folder, 'sound'), '');
  Object.assign(process.env, { BENCH_FOLDER: folder, BENCH_SOUND: path.join(folder, 'sound'), RECORDER_PROC: folder, PATH: folder + ':' + process.env.PATH });
}
const { BenchRun, DEFAULTS, EXIT, choose } = require('../../tools/pi-window/bench.cjs');
const { STEPS } = require('../../tools/pi-window/bench-steps.cjs');
const { FakePi, HOST, TOKEN } = require('./fake-pi.cjs');

const REPO = path.resolve(__dirname, '..', '..');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let runs = 0;
const settings = (more) => ({ ...DEFAULTS, host: HOST, out: path.join(folder, 'run-' + process.pid + '-' + runs++), idleSeconds: 0.5, timeScale: 0.01, lookMs: 100, settleMs: 500, putBackMs: 40000, answerMs: 10000, helpers: folder, tripMs: [4, 40], creepMs: 40, pressMs: 60, beatMs: 60, beatSpreadMs: 60, lockFile: path.join(folder, 'pi.lock'), ...more });

if (process.argv[2] === '--child') {
  const bench = new BenchRun(settings({ timeScale: 1 }), { token: async () => TOKEN, close: () => {} });
  bench.go(STEPS.filter((s) => s.id === 'hour'));
  return;
}

let failures = 0;
const expect = (what, good, seen) => { if (!good) failures++; console.log((good ? 'ok   ' : 'FAIL ') + what + (good ? '' : ': ' + JSON.stringify(seen))); };
const until = async (reached, ms) => { for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (reached()) return true; return reached(); };

(async () => {
  for (const name of ['power-sampler', 'pmu-blocks']) fs.writeFileSync(path.join(folder, name), '');
  const pi = new FakePi(process.env.BENCH_SOUND);
  await pi.open();
  const untouched = () => !pi.loops.size && !pi.recording && !pi.synth && pi.inputs.join() === '1,1' && pi.levels.join() === '0.5,0.5' && !pi.held.size && pi.governorName === 'performance' && !pi.helpersThere && pi.dials.untouched();
  const run = async (ids, more = {}, restarts = 'board') => {
    const cfg = settings(more);
    const said = [];
    const bench = new BenchRun(cfg, pi.shell(), { say: (t) => { said.push(t); if (process.env.BENCH_TALK) console.log(t); } });
    const going = bench.go(choose(STEPS, { only: ids, restarts }));
    return { bench, said, going, state: (id) => bench.results.find((r) => r.id === id), report: () => fs.readFileSync(path.join(cfg.out, 'report.md'), 'utf8') };
  };
  const scenes = {
    async whole() {
      const r = await run(null, { timeScale: 0.004 });
      const code = await r.going;
      expect('every step passes on a healthy MC-420', code === EXIT.good && r.bench.results.length === STEPS.filter((s) => !s.onlyAsked).length && r.bench.results.every((x) => x.state === 'PASS'), r.bench.results.filter((x) => x.state !== 'PASS'));
      expect('the EP-40 stands still through all of it', !pi.clockEverHeard, pi.clockEverHeard);
      expect('it is put back and the lock is free', untouched() && !fs.existsSync(path.join(folder, 'pi.lock')), pi.status());
      const trip = r.state('trip').rows.find((x) => /^from a synth key/.test(x.what));
      expect('the time from a synth key to its sound is read from the simulated sound card (9 ms and its own lag)', trip && trip.value > 4 && trip.value < 40, trip);
      const beat = r.state('page').rows.find((x) => /^beat on the page/.test(x.what));
      expect('the beat on the page is compared with the sound', beat && beat.good === true, beat);
      expect('the token was used and is in no report', pi.asked.includes('token true') && !pi.asked.includes('token false') && !r.report().includes(TOKEN));
    },
    async played() {
      const r = await run('hour,crash', { timeScale: 1 });
      await until(() => pi.loops.size === 2, 30000);
      const at = Date.now();
      pi.played();
      const code = await r.going;
      expect('somebody plays: it stops, takes back only its own and skips the rest', code === EXIT.played && untouched() && r.state('hour').state === 'NOT_MEASURED' && r.state('crash').state === 'SKIPPED' && Date.now() - at < 15000, r.bench.results);
      expect('the report says who stopped it', /STOPPED: somebody plays/.test(r.report()));
    },
    async hanging() {
      pi.hanging = 'firewall';
      const r = await run('firewall,display-playing,irq', { limitScale: 0.004 });
      const code = await r.going;
      pi.hanging = null;
      expect('a step that hangs ends at its limit and the next one runs', r.state('firewall').state === 'NOT_MEASURED' && /limit/.test(r.state('firewall').why) && r.state('irq').state === 'PASS', r.bench.results);
      expect('a play step cut by its limit leaves nothing behind', r.state('display-playing').state === 'NOT_MEASURED' && untouched() && code === EXIT.good, [code, pi.status()]);
    },
    async newImage() {
      pi.levelsKnown = false;
      const r = await run('boot,irq');
      const code = await r.going;
      expect('a restart into the first image that tells its input levels is not a change of them', code === EXIT.good && r.state('boot').state === 'PASS' && r.state('irq').state === 'PASS' && untouched(), [code, r.bench.results, r.bench.notPutBack]);
    },
    async othersLoops() {
      pi.loops.set(7, 40);
      const r = await run('irq,first-loop,crash');
      await r.going;
      expect('loops that are not ours are never touched', pi.loops.has(7) && r.state('irq').state === 'PASS' && r.state('first-loop').state === 'SKIPPED' && r.state('crash').state === 'SKIPPED', r.bench.results);
      pi.loops.clear();
    },
    async loudInput() {
      pi.inputPeak = 0.4;
      const pressed = pi.injected;
      const r = await run('trip');
      await r.going;
      pi.inputPeak = 0.002;
      expect('something plays into the input: no round trip and no press but the two that stop the EP-40', r.state('trip').state === 'NOT_MEASURED' && /plays into the input/.test(r.state('trip').why) && pi.injected - pressed <= 4, r.bench.results);
    },
    async tooLoud() {
      const r = await run('hour,irq', { timeScale: 0.1 });
      await until(() => pi.loops.size === 4, 60000);
      pi.masterPeak = 0.4;
      await until(() => r.state('hour'), 30000);
      pi.masterPeak = 0.05;
      const code = await r.going;
      expect('an output over 0.35 ends any step that plays, and the next one runs', code === EXIT.good && /louder than/.test(r.state('hour').why) && r.state('irq').state === 'PASS' && untouched(), r.bench.results);
    },
    async depth() {
      const r = await run('start-depth,late-blocks', { timeScale: 0.02 });
      const code = await r.going;
      expect('five starts are read, and late blocks under four conditions', code === EXIT.good && r.state('start-depth').state === 'PASS' && r.state('late-blocks').rows.filter((x) => /^late blocks/.test(x.what)).length === 4 && untouched(), r.bench.results);
    },
    async levelsAndLoss() {
      const good = await run('input-level,sender-lost', { timeScale: 0.1 });
      const code = await good.going;
      expect('an input level is turned, heard and put back, and a lost sender lets go', code === EXIT.good && ['input-level', 'sender-lost'].every((id) => good.state(id).state === 'PASS') && good.state('input-level').rows.some((x) => /-6 dB against/.test(x.what) && x.good) && untouched(), good.bench.results);
      pi.neverLetsGo = true;
      const stuck = await run('sender-lost', { timeScale: 0.1 });
      await stuck.going;
      pi.neverLetsGo = false;
      expect('a sender that is never let go fails, and nothing stays held', stuck.state('sender-lost').state === 'FAIL' && untouched(), stuck.bench.results);
      const cut = await run('input-level', { timeScale: 1 });
      await until(() => pi.clockPlays, 20000);
      pi.played();
      const left = await cut.going;
      expect('somebody plays while the level is down: it goes back to 0 dB and the EP-40 stops', left === EXIT.played && untouched() && !pi.clockPlays, [left, pi.levels, pi.clockPlays]);
    },
    async koStart() {
      pi.clockEverHeard = pi.loudWhilePlaying = false;
      const good = await run('ko-start', { timeScale: 0.05 });
      const code = await good.going;
      const row = (r, what) => r.state('ko-start').rows.find((x) => what.test(x.what));
      expect('the KO take restarts, keeps the EP-40 at a quarter, reads its first hit and puts everything back', code === EXIT.good && good.state('ko-start').state === 'PASS' && Math.abs(Number(String(row(good, /^first hit/).value).split(', ')[0]) - 40) < 3 && untouched() && !pi.clockPlays, [good.bench.results, pi.levels, pi.clockPlays]);
      expect('the step is not in the full bench', !choose(STEPS, { only: null, restarts: 'board' }).some((s) => s.id === 'ko-start'));
      const going = await run('ko-start', { timeScale: 0.02 });
      await until(() => pi.clockPlays, 60000);
      fs.appendFileSync(process.env.BENCH_SOUND, JSON.stringify({ lose: Date.now() + 1000 }) + '\n');
      await going.going;
      expect('a take in which the recorder lost audio is done again, and the EP-40 stops before its level comes back', going.state('ko-start').state === 'PASS' && row(going, /^takes done again/).value === 1 && !pi.loudWhilePlaying && untouched(), [going.bench.results, pi.loudWhilePlaying]);
      pi.lateStart = 9000;
      const late = await run('ko-start', { timeScale: 0.02 });
      await late.going;
      pi.lateStart = 0;
      expect('a Start that leaves 9 ms late fails', late.state('ko-start').state === 'FAIL' && row(late, /^Start sent/).good === false && untouched(), late.bench.results);
    },
    async broken() {
      pi.brokenJournal = true;
      const r = await run('crash');
      const code = await r.going;
      pi.brokenJournal = false;
      expect('loops that do not come back fail', code === EXIT.failed && r.state('crash').state === 'FAIL' && untouched(), r.bench.results);
      const x = await run('hour', { timeScale: 0.004 });
      await until(() => pi.loops.size === 4, 40000);
      await sleep(4000);
      pi.xruns++;
      expect('an xrun during the hour fails', (await x.going) === EXIT.failed && x.state('hour').state === 'FAIL', x.bench.results);
    },
    async killed() {
      const child = spawn(process.execPath, [__filename, '--child'], { stdio: 'ignore' });
      const borrowed = await until(() => pi.loops.size === 1 && pi.synth, 40000);
      child.kill('SIGKILL');
      expect('killed in the middle, everything is put back', borrowed && await until(untouched, 20000), pi.status());
    },
    async heat() {
      const everythingUp = () => [[8, 1], [8, 7], [9, 2], [2, 0], [2, 6], [4, 1], [4, 7]].every(([page, dial]) => pi.dials.most[page][dial] > 0.99) && pi.dials.most[0][0] > 0.49 && pi.dials.most[0][1] > 0.49 && pi.dials.most[8][5] > 0.09 && pi.dials.most[0][3] === 0 && pi.dials.most[9][3] === 0;
      fs.writeFileSync(path.join(folder, 'pi.lock'), JSON.stringify({ holder: 'somebody', until: Date.now() + 1e6 }));
      const run2 = await run('load-heat', { lock: 'held', timeScale: 0.05 });
      const code = await run2.going;
      const said = run2.said.join('\n');
      expect('load and heat runs under the lock of the session and puts all dials back', code === EXIT.good && everythingUp() && untouched() && fs.existsSync(path.join(folder, 'pi.lock')), [code, run2.bench.results, run2.bench.notPutBack, pi.dials]);
      expect('its table has the load of the cores in the middle phase', /core 1 busy, % +20\.0 +20\.0 +20\.0 +62\.0 +62\.0 +62\.0 +20\.0/.test(said) && /synth voices +0 .* 6 /.test(said), said);
      expect('with the helpers the clock is the measured one', /ARM clock measured, MHz +1500/.test(said), said);
      fs.rmSync(path.join(folder, 'pi.lock'));
      pi.heatWords = '- - -';
      const bare = await run('load-heat', { timeScale: 0.02, helpers: null });
      pi.dials.most = JSON.parse(JSON.stringify(pi.dials.value));
      await until(() => bare.said.some((line) => /after the dials of page 4/.test(line)), 60000);
      await sleep(2500);
      pi.shed += 3;
      await bare.going;
      const words = bare.said.join('\n');
      expect('what the board does not give reads NOT MEASURED', ['temperature, C', 'ARM clock the kernel set, MHz', 'ARM clock measured, MHz', 'throttled word, all bits seen'].every((w) => new RegExp(w + ' +NOT MEASURED').test(words)) && /voices shed a second .* 3 +0 /.test(words) && untouched(), words);
      pi.heatWords = '51500 1800000 0x0';
      const hands = await run('load-heat', { timeScale: 0.2 });
      await until(() => pi.dials.value[4][1] > 0.99, 60000);
      const at = Date.now();
      pi.played();
      const left = await hands.going;
      expect('somebody plays under full load: it stops and puts everything back', left === EXIT.played && untouched() && Date.now() - at < 45000, [left, Date.now() - at, pi.status(), pi.dials]);
      const loud = await run('load-heat', { timeScale: 0.2 });
      await until(() => pi.dials.value[4][1] > 0.99, 60000);
      pi.masterPeak = 0.5;
      await loud.going;
      pi.masterPeak = 0.05;
      expect('a loud output ends it', loud.state('load-heat').state === 'NOT_MEASURED' && /louder than/.test(loud.state('load-heat').why) && untouched(), loud.bench.results);
    },
    async cableAndPower() {
      const pulled = await run('cable-out', { timeScale: 0.2 });
      expect('the sound runs on while the cable is out', (await pulled.going) === EXIT.good && pulled.state('cable-out').state === 'PASS' && pi.cableOut > 0 && untouched(), pulled.bench.results);
      const cut = await run('power-cut', { timeScale: 0.01 });
      expect('a board that is reset comes back as the same instrument', (await cut.going) === EXIT.good && cut.state('power-cut').state === 'PASS' && untouched(), cut.bench.results);
    },
    async fullLoad() {
      const r = await run('full-load', { timeScale: 0.01 });
      const code = await r.going;
      const cleared = r.state('full-load').rows.find((x) => /^sharpest bend/.test(x.what));
      expect('twenty loops, a volume effect on each, chords, CLEAR ALL without a click, everything put back', code === EXIT.good && pi.volumeEffects.size === 20 && cleared && cleared.good === true && untouched(), [code, pi.volumeEffects.size, r.bench.results, r.bench.notPutBack]);
    },
    async koSync() {
      const synced = await run('ko-sync', { timeScale: 0.1 }, 'aloop');
      const syncCode = await synced.going;
      expect('the EP-40 is heard against the loop with eight loops under volume effects beside it', syncCode === EXIT.good && synced.state('ko-sync').state === 'PASS' && untouched(), [syncCode, synced.bench.results, synced.said]);
    },
    async clicks() {
      const clicksTake = async (name) => {
        const take = spawn(process.execPath, [path.join(REPO, 'tools/audio/scarlett-takes.cjs'), '--mode=clicks', '--rounds=1', '--probe=1', '--host=' + HOST, '--out=' + path.join(folder, name)], { env: { ...process.env, PI_TOKEN: TOKEN } });
        let said = '';
        take.stdout.on('data', (d) => { said += d; });
        take.stderr.on('data', (d) => { said += d; });
        const code = await new Promise((r) => take.on('close', r));
        const read = spawnSync('python3', ['-I', path.join(REPO, 'tools/audio/scarlett-clicks.py'), path.join(folder, name)]);
        return { code, said, judged: read.status, words: read.stdout.toString() };
      };
      const good = await clicksTake('clicks');
      const { code, said } = good;
      expect('the clicks take brings four loops back without reaching full scale', code === 0 && !/TOO LOUD/.test(said) && /clear undone \{"loops":4/.test(said) && /INPUT QUIET/.test(said) && untouched(), [said, pi.dials]);
      expect('loops that sound are judged', good.judged === 0 && /"clicks": 0/.test(good.words), good.words);
      pi.chordsDead = true;
      const dead = await clicksTake('dead');
      pi.chordsDead = false;
      expect('loops as quiet as the silence before them are not measured', dead.judged === 2 && /NOT MEASURED/.test(dead.words), dead.words);
    },
  };
  let refused = 0;
  for (const wrong of [{ only: 'boot', restarts: 'aloop' }, { only: 'crash', restarts: 'none' }, { only: 'nothing', restarts: 'none' }]) try { choose(STEPS, wrong); } catch { refused++; }
  expect('restarts are never run unasked', refused === 3 && choose(STEPS, { restarts: 'none' }).every((s) => s.kind === 'read' || s.kind === 'play'));
  for (const [name, scene] of Object.entries(scenes)) if (!process.argv[2] || process.argv[2].split(',').includes(name)) await scene();
  pi.close();
  fs.rmSync(folder, { recursive: true });
  console.log(failures ? 'FAIL ' + failures : 'PASS');
  process.exit(failures ? 1 : 0);
})();
