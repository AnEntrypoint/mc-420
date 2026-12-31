'use strict';
const fs = require('fs');
const path = require('path');
const { SYNTH_BUTTON, INPUT_PADS, INPUT_NOT_QUIET, CLOCK_PLAYER_INPUT, QUARTER_LEVEL } = require('../audio/borrowed-rig.cjs');
const { record, digitalMaster } = require('../audio/scarlett-capture.cjs');
const { openPage, hostMs } = require('../audio/portal-page.cjs');
const { clickAt, cutAt, CUT_DROP_DB, noteHz, onsetsInTake, samplesInTake, quantile } = require('./bench-sound.cjs');
const { judgeDials, judgeUndo, TOO_NOISY } = require('./loops-heard.cjs');

const REPO = path.resolve(__dirname, '..', '..');
const HOUR_MINUTES = 60;
const PAGE_MINUTES = 10;
const BLIP_NOTE = 97;
const CHORDS = [[60, 64], [57, 64], [55, 62], [53, 60]];
const LOAD_LEVEL = 8;
const LOAD_NOTES = [48, 55, 60, 64, 67, 72];
const LOAD_SECONDS = 300;
const IDLE_SECONDS = 60;
const SAME_NOTES_MS = 4000;
const LOUDEST_MASTER = 0.35;
const NOISE_STAYS_QUIET = 0.1;
const DRIVE_RUNS_QUIETLY = 0.1;
const GRAINS_DO_NOT_GROW = 0.5;
const ECHO_DOES_NOT_GROW = 0.5;
const TAIL_DOES_NOT_PILE_UP = 0.15;
const PEAK_LOOKS = 12;
const DARK_CUTOFF = 0.25;
const ONE_NOTE_IN_THE_LOOPS = [[48], [], [], []];
const EVERY_LOOP = 20;
const A_NOTE_IN_EVERY_FIFTH = Array.from({ length: EVERY_LOOP }, (_, loop) => (loop % 5 ? [] : [[48, 60, 67, 72][loop / 5]]));
const VOLUME_EFFECTS = 8;
const VOLUME_EFFECT_AT = 0.8;
const FULL_LOAD_SECONDS = 600;
const EIGHT_NOTES = [48, 55, 60, 64, 67, 71, 74, 79];
const HELD_BETWEEN_STRIKES_MS = 80;
const STRUCK_AGAIN_AFTER_MS = 16;
const HEARD_BEFORE_THE_CLEAR_MS = 3000;
const HEARD_AFTER_THE_CLEAR_MS = 1000;
const A_CLICK_IS_LOUDER_BY_DB = 3;
const STATIONS_UP = [
  { page: 8, to: { 0: TAIL_DOES_NOT_PILE_UP, 1: 1, 2: 1, 3: NOISE_STAYS_QUIET, 4: 1, 5: DRIVE_RUNS_QUIETLY, 6: 1, 7: 1 } },
  { page: 9, to: { 1: GRAINS_DO_NOT_GROW, 2: 1, 4: 1, 5: 1, 6: 1, 7: 1 } },
  { page: 0, to: { 0: ECHO_DOES_NOT_GROW, 1: ECHO_DOES_NOT_GROW } },
  { page: 2, to: { 0: 1, 1: 1, 2: 1, 6: 1, 7: 1 } },
  { page: 4, to: { 1: 1, 2: 1, 6: 1, 7: 1 } },
];
const FIRST_AUDIO_MOST = 17.6;
const DEPTH_STARTS = 5;
const LANDS_WITHIN_SECONDS = 15;
const LATE_MINUTES = 2;
const RESTARTED_AFTER_BOOT = 180;
const PMU_SECONDS = 60;
const BLOCKS_PER_SECOND = 750;
const CLOCK_TICKS_PER_SECOND = 100;

const KO_ROUNDS = 4;
const KO_TAKES_LOST_AT_MOST = 4;
const RECORDER_LOST = 'the recorder lost audio';
const LOOP_TAKES_LOST_AT_MOST = 2;
const KO_LEAD_MS = 24;
const KO_START_LEAVES_WITHIN_MS = 2;
const KO_FIRST_HIT_MOST_MS = 60;
const KO_ON_THE_GRID_FROM_BEAT = 2;
const HALF_LEVEL = [45];
const UNITY_LEVEL = [64];
const START_STOP_PAD = 87;
const DUB_PAD = 67;
const STOP_ALL_BUTTON = 81;
const LINK_LOST_SECONDS = 8;
const LETS_GO_WITHIN = 3.6;

const number = (text) => Number.parseFloat(text);
const between = (v, [least, most]) => v >= least && v <= most;

async function identity(step) {
  const said = await step.ask('identity');
  const s = await step.answers();
  step.run.facts.commit = s.build && s.build.commit;
  return { said, s };
}

async function build(step) {
  const { said, s } = await identity(step);
  const recorded = JSON.parse(said.record || '{}');
  step.expect('build.commit in the status', s.build.commit, s.build.commit && s.build.commit === recorded.commit, 'aloop.build says ' + recorded.commit);
  step.note('sha256 of the running binary file', said.sha);
  if (step.cfg.commit) step.expect('the build that was asked for', s.build.commit, s.build.commit.startsWith(step.cfg.commit), step.cfg.commit);
}

function judgeStart(step, said) {
  step.expect('uname -r', said.kernel, said.kernel === step.cfg.kernel, step.cfg.kernel);
  step.expect('realtime kernel', said.version, /PREEMPT_RT/.test(said.version), 'PREEMPT_RT');
  step.expect('root that booted', said.root, /^prebuilt/.test(said.root), 'prebuilt');
  if (said.firstAudio && number(said.firstAudio) > RESTARTED_AFTER_BOOT) step.note('first audio block, s after the kernel', 'NOT_MEASURED: aloop was restarted since the board started');
  else if (said.firstAudio) step.expect('first audio block, s after the kernel', number(said.firstAudio), number(said.firstAudio) <= FIRST_AUDIO_MOST, 'at most ' + FIRST_AUDIO_MOST);
  step.expect('failed firmware in dmesg', number(said.firmwareFailures), number(said.firmwareFailures) === 0, 0);
  step.expect('crashed services', number(said.crashed), number(said.crashed) === 0, 0);
}

async function start(step) { judgeStart(step, (await identity(step)).said); }

async function devices(step) {
  const said = await step.ask('devices');
  const wifiOff = (await step.ask('wifi')).role === 'off';
  if (wifiOff) step.note('Wi-Fi driver files', 'NOT_MEASURED: Wi-Fi is off after five idle minutes, the wifi step brings it up');
  for (const [key, what] of [['usbCards', 'USB cards'], ['midiPorts', 'MIDI ports'], ['wifiDriver', 'Wi-Fi driver files'], ['bluetooth', 'Bluetooth radios'], ['dri', 'graphics devices']]) if (!(wifiOff && key === 'wifiDriver')) step.expect(what, number(said[key]), number(said[key]) >= 1, 'at least 1');
  step.note('HDMI screens connected', number(said.screens));
  step.note('last [display] line', said.displayLine || 'none');
}

async function irq(step) {
  const said = await step.ask('irq');
  const isolated = new Set(expandCores(said.isolated));
  const threads = said.all.thread || [];
  if (!threads.length) step.notMeasured('no USB interrupt thread found');
  for (const line of threads) {
    const [name, priority, , cores] = line.split(' ');
    step.expect(name + ' priority', number(priority), number(priority) === 90, 90);
    step.expect(name + ' cores', cores, !expandCores(cores).some((c) => isolated.has(c)), 'none of ' + said.isolated);
  }
}

function expandCores(text) {
  return String(text || '').split(',').filter(Boolean).flatMap((part) => {
    const [from, to = from] = part.split('-').map(Number);
    return Array.from({ length: to - from + 1 }, (_, k) => from + k);
  });
}

async function firewall(step) {
  const said = await step.ask('firewall');
  step.expect('rule that drops SSH over Wi-Fi', number(said.ssh), number(said.ssh) === 1, 1);
  step.expect('rule that drops the reboot over Wi-Fi', number(said.reboot), number(said.reboot) === 1, 1);
  step.expect('remote token', said.token, said.token === 'present', 'present');
}

function threadCosts(said, seconds) {
  const rows = (list) => new Map((list || []).map((line) => { const [tid, ...v] = line.split(' ').map(Number); return [tid, v]; }));
  const from = rows(said.all.from);
  const total = { wakeups: 0, corePercent: 0, runUs: 0, threads: 0 };
  for (const [tid, [wakeups, user, system, run]] of rows(said.all.to)) {
    const before = from.get(tid) || [0, 0, 0, 0];
    total.threads++;
    total.wakeups += wakeups - before[0];
    total.corePercent += (user + system - before[1] - before[2]) / CLOCK_TICKS_PER_SECOND / seconds * 100;
    total.runUs += ((run || 0) - (before[3] || 0)) / 1000 / seconds;
  }
  return total;
}

async function costs(step, seconds, process, thread) {
  const s = Math.max(1, Math.round(step.seconds(seconds) / 1000));
  const said = await step.ask('wakes', [s, process, ...(thread ? [thread] : [])], s * 1000 + 30000);
  return { said, ...threadCosts(said, s), seconds: s };
}

async function portalIdle(step) {
  const before = await step.answers();
  const cost = await costs(step, 60, 'aloop-portal');
  if (cost.said.missing) step.notMeasured('aloop-portal does not run');
  if (number(cost.said.pages) > 0) step.notMeasured('a page is open somewhere');
  step.expect('wakeups in ' + cost.seconds + ' s with no page open', cost.wakeups, cost.wakeups === 0, 0);
  step.expect('new xruns', (await step.answers()).xruns - before.xruns, (await step.answers()).xruns === before.xruns, 0);
}

async function display(step, most) {
  const cost = await costs(step, 60, 'aloop', 'aloop-display');
  if (!cost.threads) step.notMeasured('no display thread runs: plug in an HDMI screen or the Matrix Orbital');
  const each = cost.wakeups / cost.seconds;
  step.expect('wakeups a second of ' + cost.threads + ' display threads', Number(each.toFixed(1)), each <= most * cost.threads, 'at most ' + most + ' a thread');
  step.note('CPU, us a second', Math.round(cost.runUs));
}

async function synthOn(step, rig) {
  if (!rig.latest.synth.engaged) { await step.guarded(rig.shifted(SYNTH_BUTTON)); await step.wait(1200); }
}

async function hold(step, rig, notes, ms, level = LOAD_LEVEL) {
  for (const note of notes) rig.send([0x91, note, level]);
  await step.wait(ms);
  for (const note of notes) rig.send([0x81, note, 0]);
}

async function loops(step, rig, count, notesOf = ONE_NOTE_IN_THE_LOOPS) {
  for (const pad of INPUT_PADS) { await step.guarded(rig.press(pad)); await step.wait(300); }
  await synthOn(step, rig);
  await step.guarded(rig.turnSynth({ CUTOFF: DARK_CUTOFF }));
  for (const [loop, notes] of notesOf.slice(0, count).entries()) {
    const holding = hold(step, rig, notes, loop ? 1500 : 3500);
    holding.catch(() => {});
    await step.wait(300);
    await step.guarded(rig.startLoop(loop));
    await step.wait(loop ? 1940 : 3940);
    await step.guarded(rig.finishLoop(loop));
    await holding;
    await step.wait(2500);
  }
  const s = await step.answers();
  if (s.loopers.content !== 2 ** count - 1) throw new Error('the loops were not recorded: content ' + s.loopers.content);
  return s;
}

async function chords(step, rig, ms) {
  let k = 0;
  for (const end = Date.now() + ms; Date.now() < end; k++) {
    await hold(step, rig, CHORDS[k % CHORDS.length], Math.min(1200, ms));
    await step.wait(Math.min(1500, ms));
  }
}

function flat(step, before, after) {
  for (const [what, read] of [['new xruns', (s) => s.xruns], ['new skipped frames', (s) => s.skipped_frames], ['late synth blocks', (s) => s.synth.late], ['times the sample pool ran out', (s) => s.pool.exhausted], ['USB recorder overruns', (s) => s.usb_rec_overruns], ['stream reopens', (s) => s.audio_device.stall_reopens]]) {
    const more = read(after) - read(before);
    step.expect(what, more, more === 0, 0);
  }
  step.note('silent USB gaps', after.round_trip_hold.silent_gaps - before.round_trip_hold.silent_gaps);
  step.note('USB recording', after.usb_recording);
  step.note('synth inline, probe p99.9 us, fallbacks', [after.synth.inline, after.synth.probe_p999_us, after.synth.inline_fallbacks].join(', '));
  const played = after.knee.played_samples - before.knee.played_samples;
  step.note('samples the old clamp would have clipped, %', (100 * (after.knee.master_would_clip - before.knee.master_would_clip) / Math.max(1, played)).toFixed(3));
}

async function tripBySound(step) {
  const out = path.join(step.out, 'probes');
  const probes = Math.max(4, Math.round(step.seconds(40) / 1000));
  const take = await step.command(process.execPath, [path.join(REPO, 'tools/audio/scarlett-takes.cjs'), '--mode=probes', '--host=' + step.cfg.host, '--out=' + out, '--probe=' + probes]);
  if (take.code === INPUT_NOT_QUIET) step.notMeasured((take.out.match(/something plays into the input[^\n]*/) || ['the input is not quiet'])[0]);
  if (/no Scarlett capture node|pw-cli/.test(take.out)) step.notMeasured('the Scarlett is not on this computer');
  if (take.code !== 0) throw new Error('the probe take failed: ' + take.out.trim().split('\n').pop());
  const analysis = await step.command('python3', ['-I', path.join(REPO, 'tools/audio/scarlett-analyze.py'), out]);
  const read = JSON.parse(analysis.out);
  if (read.capture_lost_audio) step.notMeasured('the recorder lost audio');
  const trip = read.probe_latency_by_phase[0];
  if (!trip || trip.n < read.probes_sent / 2) step.notMeasured('only ' + (trip ? trip.n : 0) + ' of ' + read.probes_sent + ' probes were heard over the noise' + (/INPUT NOT QUIET/.test(take.out) ? ', the input played' : ''));
  step.note('probes heard', trip.n + ' of ' + read.probes_sent);
  step.note('ALSA round trip, frames', (await step.answers()).alsa_roundtrip_samples);
  return trip.median_ms;
}

async function trip(step) {
  const ms = await tripBySound(step);
  step.run.facts.tripMs = ms;
  step.expect('from a synth key to its sound, ms', ms, between(ms, step.cfg.tripMs), step.cfg.tripMs.join(' to '));
}

async function firstLoop(step) {
  const rig = await step.rig({ quiet: false });
  const errors = [];
  const before = await step.answers();
  for (const seconds of [1, 2, 0.73, 1, 2, 0.5]) {
    const armed = hostMs();
    await step.guarded(rig.startLoop(0));
    await step.wait(seconds * 1000 - (hostMs() - armed));
    const finished = hostMs();
    await step.guarded(rig.finishLoop(0));
    await step.wait(700);
    const s = await step.answers();
    errors.push(s.master_len_samples / 48 - (finished - armed));
    step.note('arm lead, samples', s.sample_clock.arm_lead_samples);
    await step.guarded(rig.clearOwn());
    await step.wait(900);
  }
  const worst = Math.max(...errors.map(Math.abs));
  const clamped = (await step.answers()).sample_clock.arm_leads_clamped - before.sample_clock.arm_leads_clamped;
  step.expect('loop length minus the time between the presses, ms, worst of 6', Number(worst.toFixed(2)), worst <= step.cfg.pressMs, 'at most ' + step.cfg.pressMs + ' (sent over the network)');
  step.expect('arm leads clamped', clamped, clamped === 0, 0);
}

async function displayPlaying(step) {
  const rig = await step.rig({ quiet: false });
  await loops(step, rig, 1);
  await display(step, 14);
}

async function beatOnThePage(step, rig, page) {
  const out = path.join(step.out, 'beat');
  fs.mkdirSync(out, { recursive: true });
  let capture;
  try { capture = record(out); } catch (e) { step.note('beat on the page against the sound', 'NOT_MEASURED: ' + e.message); }
  if (capture) rig.startedProcess(capture.pid);
  let stopped = !capture;
  const stop = async () => { if (!stopped) { stopped = true; await capture.stop({ host: step.cfg.host }); } };
  step.onEnd(stop);
  await synthOn(step, rig);
  const armed = hostMs();
  await step.guarded(rig.startLoop(0));
  await step.wait(900);
  const struck = hostMs();
  rig.send([0x91, BLIP_NOTE, 60]);
  await step.wait(120);
  rig.send([0x81, BLIP_NOTE, 0]);
  await step.wait(1000);
  await step.guarded(rig.finishLoop(0));
  await step.wait(1500);
  if (!capture) return;
  const loopMs = (await step.answers()).master_len_samples / 48;
  const from = hostMs();
  await step.wait(Math.max(step.seconds(40), 4 * loopMs));
  await stop();
  const { onsets, lostAudio } = onsetsInTake(out, noteHz(BLIP_NOTE));
  const heard = onsets.filter((t) => t > from);
  const wanted = Math.floor((hostMs() - from) / loopMs);
  if (lostAudio || heard.length < wanted / 2) { step.note('beat on the page against the sound', 'NOT_MEASURED: ' + (lostAudio ? 'the recorder lost audio' : heard.length + ' of about ' + wanted + ' turns were heard')); return; }
  const errors = heard.map((t) => {
    const shown = page.phraseBeatAt(t);
    if (!shown) return NaN;
    const beatMs = 60000 / shown.bpm;
    const turn = shown.beats * beatMs;
    const off = shown.beat * beatMs - (struck - armed);
    return off - Math.round(off / turn) * turn;
  }).filter(Number.isFinite);
  if (!errors.length) { step.note('beat on the page against the sound', 'NOT_MEASURED: the page showed no phrase'); return; }
  const middle = quantile(errors, 0.5);
  const spread = quantile(errors, 0.95) - quantile(errors, 0.05);
  step.expect('beat on the page against the sound, ms, median of ' + errors.length, Number(middle.toFixed(1)), Math.abs(middle) <= step.cfg.beatMs, 'within ' + step.cfg.beatMs + ' (the press and the note are sent over the network)');
  step.expect('its spread, 5 to 95 %, ms', Number(spread.toFixed(1)), spread <= step.cfg.beatSpreadMs, 'at most ' + step.cfg.beatSpreadMs);
}

async function portalPage(step) {
  const rig = await step.rig({ quiet: false });
  const page = await step.guarded(openPage(step.cfg.host));
  step.onEnd(() => page.close());
  const loud = await step.guarded(rig.quietInput()).then(() => null, (e) => { if (e.exitCode !== INPUT_NOT_QUIET) throw e; return e.message; });
  if (loud) step.note('beat on the page against the sound', 'NOT_MEASURED: ' + loud);
  else {
    await beatOnThePage(step, rig, page);
    await step.guarded(rig.clearOwn());
    await step.wait(1500);
  }
  await loops(step, rig, 4);
  const before = await step.answers();
  const playing = chords(step, rig, step.seconds(PAGE_MINUTES * 60));
  playing.catch(() => {});
  const cost = await costs(step, PAGE_MINUTES * 60 - 5, 'aloop-portal');
  await playing;
  step.run.facts.playedMinutes = PAGE_MINUTES;
  if (page.closed || !page.messages) step.notMeasured('the page lost its connection');
  step.expect('aloop-portal with one visible page, % of a core', Number(cost.corePercent.toFixed(2)), cost.corePercent < 2, 'under 2');
  step.note('wakeups a second', Number((cost.wakeups / cost.seconds).toFixed(1)));
  step.expect('output latency told to the page, us, least', page.latencyUs.least, page.latencyUs.least > 0, 'never 0');
  flat(step, before, await step.answers());
}

async function hour(step) {
  const rig = await step.rig({ quiet: false });
  await loops(step, rig, 4);
  const before = await step.answers();
  const minutes = HOUR_MINUTES - (step.run.facts.playedMinutes || 0);
  const trips = [];
  const loudest = [];
  const logging = (async () => {
    for (let k = 0; !step.over; k++) {
      const peak = rig.latest.audio_peak || {};
      const minute = Math.floor(k / 60);
      loudest[minute] = Math.max(loudest[minute] || 0, peak.master || 0);
      trips.push(rig.latest.alsa_roundtrip_samples);
      await step.wait(1000);
    }
  })();
  step.onEnd(() => step.note('loudest output seen in each minute', loudest.map((v) => v.toFixed(3)).join(' ')));
  logging.catch(() => {});
  await chords(step, rig, step.seconds(minutes * 60));
  flat(step, before, await step.answers());
  step.note('minutes played', minutes);
  step.note('ALSA round trip, frames, least, median, most', [0, 0.5, 1].map((q) => quantile(trips, q)).join(', '));
  step.note('loudest input meanwhile', rig.loudestInput);
}

async function tripAfter(step) {
  const ms = await tripBySound(step);
  step.expect('from a synth key to its sound after the play, ms', ms, between(ms, step.cfg.tripMs), step.cfg.tripMs.join(' to '));
  if (step.run.facts.tripMs) step.expect('creep, ms', Number((ms - step.run.facts.tripMs).toFixed(2)), Math.abs(ms - step.run.facts.tripMs) <= step.cfg.creepMs, 'within ' + step.cfg.creepMs);
}

function boardSeconds(lines) {
  const read = (word) => (word === '-' || word === undefined ? null : Number(word));
  const rows = lines.map((line) => line.split(' ')).map(([at, milliC, khz, throttled, core1, core3]) => ({ at: Number(at), tempC: read(milliC) === null ? null : read(milliC) / 1000, mhz: read(khz) === null ? null : read(khz) / 1000, throttled: throttled === '-' ? null : throttled, ticks: [read(core1), read(core3)] }));
  return rows.slice(1).map((row, k) => {
    const seconds = row.at - rows[k].at;
    const busy = row.ticks.map((t, n) => (t === null || rows[k].ticks[n] === null || t < rows[k].ticks[n] || !(seconds > 0) ? null : (t - rows[k].ticks[n]) / CLOCK_TICKS_PER_SECOND / seconds * 100));
    return { ...row, core1: busy[0], core3: busy[1] };
  });
}

const COUNTED = { xruns: (s) => s.xruns, gaps: (s) => s.round_trip_hold && s.round_trip_hold.silent_gaps, late: (s) => s.synth.late, shed: (s) => s.synth.shed };
const HEAT_ROWS = [
  ['core 1 busy, %', 'core1', 1], ['core 3 busy, %', 'core3', 1], ['temperature, C', 'tempC', 1], ['ARM clock the kernel set, MHz', 'mhz', 0, 'low'], ['ARM clock measured, MHz', 'measuredMhz', 0, 'low'],
  ['new xruns a second', 'xruns', 0], ['new silent USB gaps a second', 'gaps', 0], ['new late synth blocks a second', 'late', 0], ['new voices shed a second', 'shed', 0], ['synth voices', 'voices', 0], ['loudest master', 'master', 3],
];

async function heatPhase(step, name, seconds) {
  const wanted = Math.max(3, Math.round(step.seconds(seconds) / 1000));
  const samples = [];
  const measured = [];
  const flags = [];
  if (step.run.facts.helpers) {
    let helperPid = null;
    step.onEnd(() => step.run.shell.kill(helperPid));
    step.run.shell.helper('power-sampler', [String(wanted), '1', '--json'], (line) => {
      if (line.startsWith('PID ')) { helperPid = Number(line.slice(4)); return; }
      if (!line.trim().startsWith('{')) return;
      const said = JSON.parse(line);
      measured.push(said.arm_mhz);
      flags.push(said.throttled);
    }, (wanted + 30) * 1000).catch(() => {});
  }
  const file = await step.guarded(step.run.shell.start('heat', [wanted]));
  step.onEnd(() => step.run.shell.forget(file));
  let last = await step.answers();
  const first = last;
  for (let k = 0; k < wanted; k++) {
    await step.wait(1000);
    const s = await step.status();
    if (!s) { samples.push({}); continue; }
    const row = { voices: s.synth.voices, master: s.audio_peak && s.audio_peak.master };
    for (const [key, read] of Object.entries(COUNTED)) row[key] = Number.isFinite(read(s)) && Number.isFinite(read(last)) ? read(s) - read(last) : null;
    samples.push(row);
    last = s;
    if (row.master >= LOUDEST_MASTER) step.notMeasured('the output reached ' + row.master + ', louder than the ' + LOUDEST_MASTER + ' allowed');
  }
  let said = {};
  for (let k = 0; k < 10 && !said.done; k++) { await step.wait(500); said = await step.guarded(step.run.shell.read(file)).catch((e) => { if (step.over) throw e; return {}; }); }
  await step.run.shell.forget(file);
  const board = boardSeconds((said.all && said.all.s) || []);
  const values = (key) => (key === 'measuredMhz' ? measured : [...board, ...samples].map((r) => r[key])).filter((v) => typeof v === 'number' && Number.isFinite(v));
  const words = [...board.map((r) => r.throttled), ...flags].filter((w) => typeof w === 'string').map((w) => parseInt(w, 16));
  return { name, values, throttled: words.length ? '0x' + words.reduce((a, b) => (a | b) >>> 0, 0).toString(16) : null, gap: last.round_trip_hold && last.round_trip_hold.silent_gaps > first.round_trip_hold.silent_gaps ? last.round_trip_hold.last_gap : null };
}

function heatTable(phases) {
  const table = [['read', ...phases.flatMap((p) => [p.name + ' median', '95th', 'worst'])]];
  for (const [what, key, digits, low] of HEAT_ROWS) {
    table.push([what, ...phases.flatMap((p) => {
      const v = p.values(key);
      if (!v.length) return ['NOT MEASURED', '', ''];
      return [0.5, low ? 0.05 : 0.95, low ? 0 : 1].map((q) => quantile(v, q).toFixed(digits));
    })]);
  }
  table.push(['throttled word, all bits seen', ...phases.flatMap((p) => ['', '', p.throttled || 'NOT MEASURED'])]);
  const widths = table[0].map((_, k) => Math.max(...table.map((row) => row[k].length)));
  return table.map((row) => row.map((c, k) => (k ? c.padStart(widths[k]) : c.padEnd(widths[k]))).join('  ')).join('\n');
}

async function peakAfter(step, what) {
  let peak = 0;
  for (let k = 0; k < PEAK_LOOKS; k++) {
    await step.wait(200);
    const s = await step.status();
    peak = Math.max(peak, (s && s.audio_peak && s.audio_peak.master) || 0);
    if (peak >= LOUDEST_MASTER) step.notMeasured('the output reached ' + peak + ' after ' + what + ', louder than the ' + LOUDEST_MASTER + ' allowed');
  }
  step.run.say('  loudest master after ' + what + ': ' + peak.toFixed(3));
}

async function loadHeat(step) {
  if (step.cfg.helpers) { await helpers(step); step.run.facts.helpers = true; }
  const phases = [];
  const table = () => { if (phases.length) step.run.say(heatTable(phases)); };
  step.onEnd(table);
  phases.push(await heatPhase(step, 'idle', IDLE_SECONDS));
  const rig = await step.rig({ quiet: false });
  await step.guarded(rig.rememberStation());
  await loops(step, rig, 4);
  await peakAfter(step, 'four loops');
  for (const move of STATIONS_UP) {
    await step.guarded(rig.raiseStations([move]));
    await peakAfter(step, 'the dials of page ' + move.page);
  }
  let letGo = false;
  const playing = (async () => { while (!letGo) await hold(step, rig, LOAD_NOTES, SAME_NOTES_MS, LOAD_LEVEL); })();
  playing.catch(() => {});
  await step.wait(1500);
  phases.push(await heatPhase(step, 'load', LOAD_SECONDS));
  letGo = true;
  await playing;
  step.note('loudest input meanwhile', rig.loudestInput);
  if (await step.guarded(rig.giveBack())) throw new Error('not everything was put back');
  step.expect('loops, notes, inputs, synth and station dials', 'read back', true, 'as they were');
  phases.push(await heatPhase(step, 'after', IDLE_SECONDS));
  const all = (key) => phases.reduce((sum, p) => sum + p.values(key).reduce((a, b) => a + b, 0), 0);
  for (const [what, key] of [['new xruns', 'xruns'], ['late synth blocks', 'late']]) step.expect(what, all(key), all(key) === 0, 0);
  for (const p of phases) {
    for (const [what, key, digits] of HEAT_ROWS) { const v = p.values(key); step.note(p.name + ': ' + what + ', median, worst', v.length ? quantile(v, 0.5).toFixed(digits) + ', ' + quantile(v, /clock/.test(what) ? 0 : 1).toFixed(digits) : 'NOT MEASURED'); }
    step.note(p.name + ': throttled word', p.throttled || 'NOT MEASURED');
    if (p.gap) step.note(p.name + ': last silent gap', p.gap);
  }
  step.note('filter dials, KEYS, NOISE, DUB reverb and delay', 'filter and KEYS at rest, NOISE at ' + NOISE_STAYS_QUIET + ', DRIVE at ' + DRIVE_RUNS_QUIETLY + ', CLOUD FEED at ' + GRAINS_DO_NOT_GROW + ', BUILD TAIL at ' + TAIL_DOES_NOT_PILE_UP + ', reverb and delay at ' + ECHO_DOES_NOT_GROW);
}

async function helpers(step) {
  const { said } = await identity(step);
  if (!step.cfg.helpers || !['power-sampler', 'pmu-blocks'].every((f) => fs.existsSync(path.join(step.cfg.helpers, f)))) step.notMeasured('--helpers names no directory with power-sampler and pmu-blocks (artifact pi-lane-helpers)');
  step.onEnd(() => step.run.shell.ask('helpers_gone'));
  await step.guarded(step.run.shell.install(step.cfg.helpers));
  return number(said.pid);
}

async function blocks(step, pid) {
  const seconds = Math.max(1, Math.round(step.seconds(PMU_SECONDS) / 1000));
  const lines = { audio: [], synth: [], power: [] };
  const into = (list) => (line) => { if (line.trim().startsWith('{')) list.push(JSON.parse(line)); };
  const limit = (seconds + 60) * 1000;
  const pmu = (core) => ['--pid=' + pid, '--seconds=' + seconds, '--rate=48000', '--block=64', '--json', '--report-every=60', '--core=' + core];
  await step.guarded(Promise.all([
    step.run.shell.helper('pmu-blocks', pmu(1), into(lines.audio), limit),
    step.run.shell.helper('pmu-blocks', pmu(3), into(lines.synth), limit),
    step.run.shell.helper('power-sampler', [String(seconds), '1', '--json'], into(lines.power), limit),
  ]));
  const mhz = lines.power.map((p) => p.arm_mhz).filter(Number.isFinite);
  const summary = (list) => list.find((r) => r.mode && r.mode !== 'none');
  if (!summary(lines.audio) || !mhz.length) step.notMeasured('the counters gave nothing');
  return { audio: summary(lines.audio), synth: summary(lines.synth), mhz: mhz.reduce((a, b) => a + b, 0) / mhz.length };
}

async function whilePlaying(step, measure) {
  const rig = await step.rig({ quiet: false });
  await loops(step, rig, 4);
  const playing = chords(step, rig, step.seconds(PMU_SECONDS * 3));
  playing.catch(() => {});
  return measure();
}

async function cycles(step) {
  const pid = await helpers(step);
  await whilePlaying(step, async () => {
    const usual = await blocks(step, pid);
    step.expect('audio blocks a second', usual.audio.blocks_per_s, Math.abs(usual.audio.blocks_per_s / BLOCKS_PER_SECOND - 1) <= 0.05, '750 within 5 %');
    step.note('cycles a block, mean and p99', usual.audio.cycles.mean + ', ' + usual.audio.cycles.p99);
    step.expect('audio core, share of a block at the 99th percentile, %', Number((usual.audio.cycles.p99 / (usual.mhz * 1e6 / BLOCKS_PER_SECOND) * 100).toFixed(1)), usual.audio.cycles.p99 < 0.5 * usual.mhz * 1e6 / BLOCKS_PER_SECOND, 'under 50');
    step.note('instructions a cycle, audio', Number((usual.audio.instructions.mean / usual.audio.cycles.mean).toFixed(2)));
    if (usual.synth) step.note('instructions a cycle, synth', Number((usual.synth.instructions.mean / usual.synth.cycles.mean).toFixed(2)));
    const governor = await step.guarded(step.run.shell.governor());
    const backBy = Math.ceil(step.seconds(PMU_SECONDS) / 1000) + 120;
    await step.guarded(step.run.shell.start('governor_later', [backBy, governor]));
    step.onEnd(async () => { if (await step.run.shell.setGovernor(governor) !== governor) throw new Error('the governor is not ' + governor + ' again'); });
    await step.guarded(step.run.shell.setGovernor('powersave'));
    const slow = await blocks(step, pid);
    step.expect('red check: MHz on powersave', Math.round(slow.mhz), slow.mhz < usual.mhz * 0.9, 'well under ' + Math.round(usual.mhz));
    step.expect('red check: cycles a second on powersave', Math.round(slow.audio.cycles_per_s), slow.audio.cycles_per_s < usual.audio.cycles_per_s, 'under ' + Math.round(usual.audio.cycles_per_s));
  });
}

async function wifi(step) {
  const before = await step.ask('wifi');
  if (number(before.stations) > 0) step.notMeasured('something is joined to the Wi-Fi of the MC-420');
  const rig = await step.rig({ quiet: false });
  const first = await loops(step, rig, 1);
  if (first.link.peers > 0) step.notMeasured('a Link peer is present');
  if (!first.midi_clock.outputs) step.notMeasured('no clock output: the KO is not plugged in');
  const perSecond = first.link.bpm * 24 / 60;
  const steady = async (what, seconds) => {
    const a = await step.answers();
    const at = hostMs();
    await step.wait(Math.max(3000, step.seconds(seconds)));
    const b = await step.answers();
    const rate = (b.midi_clock.ticks - a.midi_clock.ticks) / ((hostMs() - at) / 1000);
    step.expect('clock pulses a second, ' + what, Number(rate.toFixed(1)), Math.abs(rate / perSecond - 1) <= 0.05, perSecond.toFixed(1) + ' within 5 %');
    step.expect('clock restarts, ' + what, b.midi_clock.restarts - a.midi_clock.restarts, b.midi_clock.restarts === a.midi_clock.restarts, 0);
  };
  await steady('Wi-Fi ' + (before.role || 'state unknown'), 20);
  const asked = hostMs();
  await step.ask('wifi_wake');
  const waking = steady('while Wi-Fi comes up', 20);
  waking.catch(() => {});
  let now = before;
  while (now.type !== 'AP' && hostMs() - asked < 60000) { await step.wait(500); now = await step.ask('wifi'); }
  step.expect('access point up after, s', Number(((hostMs() - asked) / 1000).toFixed(1)), now.type === 'AP', 'type AP within 60');
  await waking;
  const dropped = step.detached('wifi_drop', [10], 40000);
  dropped.catch(() => {});
  await steady('while Wi-Fi is down for 10 s', 20);
  await dropped;
  step.note('Wi-Fi afterwards', 'left on: net-idle turns it off after five idle minutes');
}

async function loudest(step, ms, read) {
  let most = 0;
  for (const end = Date.now() + ms; Date.now() < end; await step.wait(50)) most = Math.max(most, read(await step.answers()) || 0);
  return most;
}

async function inputLevel(step) {
  const before = await step.answers();
  if (!before.input_levels) step.notMeasured('this build has no input levels');
  if (before.input_levels[CLOCK_PLAYER_INPUT] !== 0.5) step.notMeasured('input 2 is not at 0 dB: it was set by hand');
  const rig = await step.rig({ quiet: false });
  const quarter = await step.guarded(rig.turnInputLevel(CLOCK_PLAYER_INPUT, QUARTER_LEVEL));
  step.expect('input levels, input 2 turned to -12 dB', quarter.join(', '), quarter[0] === before.input_levels[0] && Math.abs(quarter[1] - 0.252) < 0.005, 'input 1 as before, input 2 at 0.252');
  if (step.rows.some((r) => r.good === false)) return;
  const listen = Math.max(1500, step.seconds(8));
  const peak = (s) => s.input_peaks[CLOCK_PLAYER_INPUT];
  step.onEnd(async () => { const s = await step.run.firstStatus(); if (s.midi_clock.plays) await step.run.tapStartStop(1); });
  await step.guarded(rig.press(START_STOP_PAD));
  let s = await step.answers();
  for (const end = Date.now() + 6000; Date.now() < end && !s.midi_clock.plays; await step.wait(100)) s = await step.answers();
  const soft = s.midi_clock.plays ? await loudest(step, listen, peak) : 0;
  if (soft < 0.005) step.note('level by sound', 'NOT_MEASURED: the EP-40 is not heard on input 2');
  else {
    await step.guarded(rig.turnInputLevel(CLOCK_PLAYER_INPUT, HALF_LEVEL));
    const louder = await loudest(step, listen, peak);
    step.expect('the EP-40 at -6 dB against -12 dB, times', Number((louder / soft).toFixed(2)), louder / soft > 1.5 && louder / soft < 2.7, 'about 2');
    step.note('loudest input 2 at -12 and -6 dB', soft + ', ' + louder);
  }
  if (s.midi_clock.plays) await step.guarded(rig.press(START_STOP_PAD));
  await step.wait(300);
  const back = await step.guarded(rig.turnInputLevel(CLOCK_PLAYER_INPUT, UNITY_LEVEL));
  step.expect('input levels, turned back', back.join(', '), back.join() === before.input_levels.join(), before.input_levels.join(', '));
  const now = await step.answers();
  step.expect('inputs loopable, as before the turn', now.input_recordable.join(', '), now.input_recordable.join() === before.input_recordable.join(), before.input_recordable.join(', '));
  step.expect('new xruns', now.xruns - before.xruns, now.xruns === before.xruns, 0);
}

async function clockPortOpens(step) {
  let s = await step.answers();
  for (let looks = 0; !s.midi_clock.outputs && looks < 50; looks++) {
    await step.wait(100);
    s = await step.answers();
  }
  return s;
}

const KO_SYNC_MINUTES = 10;
const KO_DRIFTS_AT_MOST_MS = 1;
const KO_STAYS_WITHIN_MS = 3;

async function koWithTheFirstLoop(step) {
  if (!(await step.answers()).input_levels) step.notMeasured('this build has no input levels to keep the EP-40 low');
  await step.detached('service_stop', [1], 60000);
  const s = await clockPortOpens(step);
  if (!s.midi_clock.outputs) step.notMeasured('no clock output: the KO is not plugged in');
  if (s.midi_clock.plays) step.notMeasured('the EP-40 plays before the first loop');
  await step.wait(3000);
}

async function koSync(step) {
  step.onEnd(async () => { const s = await step.run.firstStatus(); if (s.midi_clock.plays) await step.run.tapStartStop(1); });
  await koWithTheFirstLoop(step);
  const out = path.join(step.out, 'take');
  const minutes = Math.max(1, KO_SYNC_MINUTES * step.cfg.timeScale);
  const take = await takeByEar(step, [path.join(REPO, 'tools/audio/ko-start-take.cjs'), '--host=' + step.cfg.host, '--out=' + out, '--rounds=1', '--quiet', '--minutes=' + minutes]);
  if (/no Scarlett capture node|pw-cli/.test(take.out)) step.notMeasured('the Scarlett is not on this computer');
  if (take.code !== 0) throw new Error('the take failed: ' + take.out.trim().split('\n').pop());
  const analysis = await step.command('python3', ['-I', path.join(REPO, 'tools/audio/ko-sync-analyze.py'), out]);
  if (analysis.code !== 0) throw new Error('the take cannot be read: ' + analysis.out.trim().split('\n').pop());
  const said = JSON.parse(analysis.out);
  if (said.verdict !== 'MEASURED') step.notMeasured(said.why);
  step.expect('drift of the KO against the loop over ' + said.seconds + ' s, ms', said.drift_ms, Math.abs(said.drift_ms) <= KO_DRIFTS_AT_MOST_MS, 'within ' + KO_DRIFTS_AT_MOST_MS);
  step.expect('95 % of the beats stay within, ms', said.within_ms_95, said.within_ms_95 <= KO_STAYS_WITHIN_MS, KO_STAYS_WITHIN_MS);
  step.note('furthest beat, ms', said.furthest_ms);
  step.note('beats read, left out', said.beats + ', ' + said.left_out);
  step.expect('new xruns', said.xruns, said.xruns === 0, 0);
  step.note('silent USB gaps', said.silent_gaps);
}

async function koStart(step) {
  if (!(await step.answers()).input_levels) step.notMeasured('this build has no input levels to keep the EP-40 low');
  step.onEnd(async () => { const s = await step.run.firstStatus(); if (s.midi_clock.plays) await step.run.tapStartStop(1); });
  const rounds = Math.max(1, Math.round(KO_ROUNDS * Math.min(1, step.cfg.timeScale * 10)));
  const read = [];
  let lost = 0;
  for (let n = 0; n < rounds; n++) {
    await step.detached('service_stop', [1], 60000);
    const s = await clockPortOpens(step);
    if (!s.midi_clock.outputs) step.notMeasured('no clock output: the KO is not plugged in');
    if (s.midi_clock.plays) step.notMeasured('the EP-40 plays before the first loop');
    await step.wait(3000);
    const out = path.join(step.out, 'round-' + n + (lost ? '-after-' + lost + '-lost' : ''));
    const take = await takeByEar(step, [path.join(REPO, 'tools/audio/ko-start-take.cjs'), '--host=' + step.cfg.host, '--out=' + out, '--rounds=1', '--first=' + n, '--quiet']);
    if (/no Scarlett capture node|pw-cli/.test(take.out)) step.notMeasured('the Scarlett is not on this computer');
    if (take.code !== 0) throw new Error('take ' + n + ' failed: ' + take.out.trim().split('\n').pop());
    const analysis = await step.command('python3', ['-I', path.join(REPO, 'tools/audio/ko-start-analyze.py'), out]);
    if (analysis.code !== 0) throw new Error('take ' + n + ' cannot be read: ' + analysis.out.trim().split('\n').pop());
    const said = JSON.parse(analysis.out);
    if (said.why === RECORDER_LOST && lost < KO_TAKES_LOST_AT_MOST) { lost++; n--; continue; }
    read.push(said);
  }
  step.note('takes done again because the recorder lost audio', lost);
  const heard = read.filter((r) => r.verdict === 'MEASURED');
  if (!heard.length) step.notMeasured('the EP-40 is not heard: ' + read.map((r) => r.why).join(', '));
  step.note('takes heard', heard.length + ' of ' + rounds + ', each after a restart of aloop, with the EP-40 standing still');
  const left = heard.map((r) => r.start_late_us / 1000 - KO_LEAD_MS);
  step.expect('Start sent after the press that ends the first loop, ms, each', left.map((v) => v.toFixed(2)).join(', '), left.every((v) => Math.abs(v) <= KO_START_LEAVES_WITHIN_MS), 'within ' + KO_START_LEAVES_WITHIN_MS);
  const hits = heard.map((r) => r.beats.find((b) => b.beat === 0)).filter(Boolean);
  if (step.heardThroughTheDigitalOutput) step.note('first hit after the press, ms, each: not judged, the delay of the digital output to this computer is not known', hits.map((b) => b.late_ms).join(', '));
  else step.expect('first hit after the press, ms, each', hits.map((b) => b.late_ms).join(', '), hits.length === heard.length && hits.every((b) => b.late_ms <= KO_FIRST_HIT_MOST_MS), 'at most ' + KO_FIRST_HIT_MOST_MS + ' (28 to 59 in 7aeca76a)');
  step.note('how alike the first hit is to the same hit one loop later, each', hits.map((b) => b.like_itself).join(', '));
  const from = heard.map((r) => r.on_the_grid_from_beat);
  step.expect('on the grid from beat, each', from.join(', '), from.every((beat) => beat !== null && beat <= KO_ON_THE_GRID_FROM_BEAT), 'at most ' + KO_ON_THE_GRID_FROM_BEAT);
}

async function senderLost(step) {
  if (!(await step.answers()).input_levels) step.notMeasured('this build is older than the letting go of lost senders');
  const rig = await step.rig({ quiet: false });
  await step.guarded(rig.rememberStation());
  const before = await loops(step, rig, 1);
  const master = (s) => s.audio_peak.master;
  const playing = await loudest(step, 4500, master);
  rig.send([0x90, DUB_PAD, 127]);
  await step.wait(150);
  rig.send([0x90, STOP_ALL_BUTTON, 127]);
  await step.wait(800);
  const cut = await loudest(step, 4500, master);
  step.expect('loudest output while STOP ALL is held under DUB, against ' + playing + ' before', cut, cut < playing / 4, 'under a quarter');
  if (!(cut < playing / 4)) return;
  const asked = hostMs();
  const lost = step.detached('sender_lost', [rig.localPort(), LINK_LOST_SECONDS], 30000);
  lost.catch(() => {});
  let back = null;
  while (back === null && hostMs() - asked < (LINK_LOST_SECONDS + 4) * 1000) {
    if (master(await step.answers()) > playing / 2) back = (hostMs() - asked) / 1000;
    else await step.wait(50);
  }
  const said = await lost;
  if (said.missing) step.notMeasured('nft is not on this MC-420');
  const after = number(said.letGoAt) - number(said.lostAt);
  step.expect('the lost sender is let go after, s', Number(after.toFixed(2)), after > 1 && after <= LETS_GO_WITHIN, 'at most ' + LETS_GO_WITHIN);
  step.expect('the loop is heard again, s after the order over SSH', back === null ? 'never' : Number(back.toFixed(1)), back !== null && back <= LETS_GO_WITHIN + 2.5, 'at most ' + (LETS_GO_WITHIN + 2.5));
  await step.guarded(rig.connectAgain());
  const now = await step.answers();
  step.expect('loops that play, one bit each', now.loopers.play, now.loopers.play === before.loopers.play, before.loopers.play);
}

async function crash(step) {
  const rig = await step.rig({ quiet: false });
  const before = await loops(step, rig, 3);
  const said = await step.detached('signal_aloop', ['KILL'], 60000);
  const after = await step.answers();
  await step.guarded(step.run.tapStartStop(after.midi_clock.plays ? 1 : 2));
  await step.wait(1000);
  step.expect('a new aloop', said.pidAfter, said.pidAfter && said.pidAfter !== said.pidBefore, 'another pid');
  const back = number(said.audioAt) - number(said.from);
  step.expect('sound back after kill -9, s', Number(back.toFixed(2)), back > 0 && back <= 1.5, 'at most 1.5');
  const now = await step.answers();
  step.expect('loops that came back', now.pool.loops_returned, now.pool.loops_returned === 3, 3);
  step.expect('places that hold a loop, one bit each', now.loopers.content, now.loopers.content === before.loopers.content, before.loopers.content);
  step.expect('loops that play, one bit each', now.loopers.play, now.loopers.play === before.loopers.play, before.loopers.play);
  step.expect('length of the first loop', now.master_len_samples, Math.abs(now.master_len_samples - before.master_len_samples) < 1, before.master_len_samples);
  step.note('build after the crash', after.build.commit);
}

async function hung(step) {
  const said = await step.detached('signal_aloop', ['STOP'], 60000);
  step.expect('a new aloop', said.pidAfter, said.pidAfter && said.pidAfter !== said.pidBefore, 'another pid');
  const back = number(said.pidAt) - number(said.from);
  step.expect('replaced after kill -STOP, s', Number(back.toFixed(2)), back > 0 && back <= 5, 'at most 5');
  await step.answers();
}

async function serviceStop(step) {
  const said = await step.detached('service_stop', [18], 90000);
  const up = number(said.stillUp) - number(said.from);
  step.expect('board still up after, s', Number(up.toFixed(1)), up >= 17, 'no reset');
  step.expect('aloop processes while stopped', number(said.running), number(said.running) === 0, 0);
  step.expect('/dev/shm/aloop-pool files', number(said.pool), number(said.pool) === 0, 0);
  await step.answers();
}

async function startDepth(step) {
  const landed = [];
  const began = [];
  for (let n = 0; n < DEPTH_STARTS; n++) {
    await step.detached('service_stop', [1], 60000);
    await step.answers();
    await step.wait(step.seconds(3));
    began.push((await step.answers()).alsa_roundtrip_samples);
    await step.wait(step.seconds(LANDS_WITHIN_SECONDS));
    const reads = [];
    for (let k = 0; k < 8; k++) { reads.push((await step.answers()).alsa_roundtrip_samples); await step.wait(step.seconds(0.5)); }
    landed.push(quantile(reads, 0.5));
  }
  const s = await step.answers();
  step.note('round trip 3 s after each start, frames', began.join(', '));
  step.expect('round trip once landed, frames, each start', landed.join(', '), landed.every((v) => between(v, step.cfg.landing)), step.cfg.landing.join(' to '));
  step.note('target, silent gaps', [s.round_trip_hold.target_samples, s.round_trip_hold.silent_gaps].join(', '));
}

async function clearHeard(step, rig) {
  const source = digitalMaster();
  const out = path.join(step.out, 'clear');
  fs.mkdirSync(out, { recursive: true });
  const take = source && record(out, source);
  if (take) { rig.startedProcess(take.pid); step.onEnd(() => take.stop({}).catch(() => {})); await step.wait(HEARD_BEFORE_THE_CLEAR_MS + 1000); }
  const at = hostMs();
  await step.guarded(rig.clearOwn());
  await step.wait(HEARD_AFTER_THE_CLEAR_MS + 1000);
  const empty = (await step.answers()).loopers.content === 0;
  step.expect('CLEAR ALL empties every loop', empty, empty, true);
  if (!take) { step.note('CLEAR ALL by sound', 'NOT MEASURED: the digital master does not reach this computer'); return; }
  await take.stop({});
  const heard = clickAt(out, at, HEARD_BEFORE_THE_CLEAR_MS, HEARD_AFTER_THE_CLEAR_MS);
  if (!heard) { step.note('CLEAR ALL by sound', 'NOT MEASURED: nothing was recorded before it'); return; }
  step.expect('sharpest bend of the sound at CLEAR ALL against the 3 s before, dB', Number(heard.louderDb.toFixed(1)), heard.louderDb < A_CLICK_IS_LOUDER_BY_DB, 'less than ' + A_CLICK_IS_LOUDER_BY_DB);
  const cut = cutAt(out, at, HEARD_BEFORE_THE_CLEAR_MS - 100, HEARD_AFTER_THE_CLEAR_MS);
  if (cut) step.expect('the loudest fall of the sound within 1 ms that lasts 3 ms at CLEAR ALL, dB', Number(cut.dropDb.toFixed(1)), cut.dropDb > CUT_DROP_DB, 'more than ' + CUT_DROP_DB + ' (a cut to silence)');
}

async function fullLoad(step) {
  const before = await step.answers();
  const rig = await step.rig({ quiet: false });
  await step.guarded(rig.rememberStation());
  await loops(step, rig, EVERY_LOOP, A_NOTE_IN_EVERY_FIFTH);
  for (let loop = 0; loop < EVERY_LOOP; loop++) await step.guarded(rig.setVolumeEffects(loop, { [loop % VOLUME_EFFECTS]: VOLUME_EFFECT_AT }));
  await peakAfter(step, 'every loop under a volume effect');
  await step.guarded(rig.raiseStations(STATIONS_UP));
  await peakAfter(step, 'the dials of the stations');
  let letGo = false;
  const playing = (async () => { while (!letGo) { await hold(step, rig, EIGHT_NOTES, HELD_BETWEEN_STRIKES_MS); await step.wait(STRUCK_AGAIN_AFTER_MS); } })();
  playing.catch(() => {});
  await step.wait(1500);
  const phase = await heatPhase(step, 'full load', FULL_LOAD_SECONDS);
  letGo = true;
  await playing;
  step.run.say(heatTable([phase]));
  const after = await step.answers();
  flat(step, before, after);
  step.expect('the synth still renders as far ahead as at the start, blocks', after.synth.blocks_ahead, after.synth.blocks_ahead === before.synth.blocks_ahead, before.synth.blocks_ahead);
  step.note('least time the synth had to spare since aloop started, us', after.synth.least_spare_us);
  step.note('notes that waited one block', after.synth.notes_held_back - before.synth.notes_held_back);
  step.note('voices shed', after.synth.shed - before.synth.shed);
  for (const [what, key, digits] of HEAT_ROWS) { const v = phase.values(key); step.note(what + ', median, worst', v.length ? quantile(v, 0.5).toFixed(digits) + ', ' + quantile(v, /clock/.test(what) ? 0 : 1).toFixed(digits) : 'NOT MEASURED'); }
  await clearHeard(step, rig);
}

function whyNotTheScarlett(take, args) {
  if (/no Scarlett capture node/.test(take.out)) return 'which is not on this computer';
  const out = args.find((a) => a.startsWith('--out='));
  if (take.code !== 0 || !out || !fs.existsSync(path.join(out.slice(6), 'meta.json'))) return null;
  const said = samplesInTake(out.slice(6)).atTheCeiling;
  return said && 'whose recording was thrown away (' + said + ')';
}

async function takeByEar(step, args) {
  const take = await step.command(process.execPath, args);
  const why = whyNotTheScarlett(take, args);
  if (!why) return take;
  step.heardThroughTheDigitalOutput = true;
  step.note('recorded from', 'the digital output of the MC-420, not the Scarlett, ' + why + ': its analog outputs are not checked');
  return step.command(process.execPath, [...args, '--source=digital']);
}

async function loopsByEar(step, mode, judge) {
  const out = path.join(step.out, 'take');
  const args = [path.join(REPO, 'tools/audio/loops-take.cjs'), '--mode=' + mode, '--host=' + step.cfg.host, '--out=' + out];
  const take = await takeByEar(step, args);
  if (/pw-cli|digital master does not reach/.test(take.out)) step.notMeasured('neither the Scarlett nor the digital output of the MC-420 reaches this computer');
  if (take.code !== 0) throw new Error('the take failed: ' + (take.out.match(/STOPPED: [^\n]*/) || [take.out.trim().split('\n').pop()])[0]);
  if (/aloop_looper/.test(JSON.parse(fs.readFileSync(path.join(out, 'meta.json'), 'utf8')).source)) step.note('recorded from', 'the digital output of the MC-420: its analog outputs are not checked');
  let said = judge(out), lost = 0, taking = args;
  const sourceOfTheTake = () => JSON.parse(fs.readFileSync(path.join(out, 'meta.json'), 'utf8')).source;
  for (;;) {
    const why = String(said.why);
    if (why.startsWith(RECORDER_LOST) && lost < LOOP_TAKES_LOST_AT_MOST) {
      lost++;
      step.note('recorded again', why);
    } else if (why.startsWith(TOO_NOISY) && !/aloop_looper/.test(sourceOfTheTake())) {
      taking = [...args, '--source=digital'];
      step.heardThroughTheDigitalOutput = true;
      step.note('recorded again', 'from the digital output of the MC-420, not the Scarlett: ' + why + ', so its analog outputs are not checked');
    } else break;
    if ((await step.command(process.execPath, taking)).code !== 0) break;
    said = judge(out);
  }
  if (said.verdict !== 'MEASURED') step.notMeasured(said.why);
  for (const [what, more] of [['new xruns', said.flat.xruns], ['silent USB gaps', said.flat.gaps], ['late synth blocks', said.flat.late]]) step.expect(what, more, more === 0, 0);
  step.expect('loops left after CLEAR ALL', said.contentAfterClear, said.contentAfterClear === 0, 0);
  return said;
}

async function loopDials(step) {
  const said = await loopsByEar(step, 'dials', judgeDials);
  const kinds = new Map();
  for (const row of said.rows) {
    const key = row.dial + ', ' + row.what.replace(/, stroke \d/, '');
    kinds.set(key, [...(kinds.get(key) || []), row]);
  }
  for (const [key, rows] of kinds) {
    const wrong = rows.filter((r) => !r.good);
    step.expect(key + ', from and to', Math.min(...rows.map((r) => r.value)) + ', ' + Math.max(...rows.map((r) => r.value)) + (wrong.length ? ', wrong on loops ' + [...new Set(wrong.map((r) => r.loop))].join(' ') : ''), !wrong.length, 'on each of ' + new Set(rows.map((r) => r.loop)).size + ' loops');
  }
  if (said.clearDb === null) step.note('CLEAR ALL by sound', 'NOT MEASURED');
  else step.expect('sharpest bend of the sound at CLEAR ALL against the 3 s before, dB', said.clearDb, said.clearDb < A_CLICK_IS_LOUDER_BY_DB, 'less than ' + A_CLICK_IS_LOUDER_BY_DB);
  if (said.cutDb !== null) step.expect('the loudest fall of the sound within 1 ms that lasts 3 ms at CLEAR ALL, dB', said.cutDb, said.cutDb > CUT_DROP_DB, 'more than ' + CUT_DROP_DB + ' (a cut to silence)');
}

async function loopUndo(step) {
  const said = await loopsByEar(step, 'undo', judgeUndo);
  for (const row of said.rows) step.expect('round ' + row.round + (row.top ? ' after FROM THE TOP: ' : ': ') + row.what, row.value, row.good, 'in its place, as loud, no click');
}

const LAB_PORT = 9402;

async function smkLink(step) {
  const tokenFile = path.join(step.out, 'token');
  step.onEnd(async () => {
    fs.rmSync(tokenFile, { force: true });
    await step.run.shell.ask('lab_door', ['shut']);
  });
  await step.ask('lab_door', ['open']);
  fs.writeFileSync(tokenFile, String(await step.run.shell.token()), { mode: 0o600 });
  const door = await step.guarded(step.run.shell.tunnel(LAB_PORT));
  step.onEnd(() => door.close());
  const played = await step.command('python3', [path.join(REPO, 'tools/lab-keyboard/joint.py'), '--port', String(door.port), '--status-host', step.cfg.host, '--token-file', tokenFile]);
  const lines = played.out.split('\n');
  const wrong = lines.filter((l) => l.startsWith('FAIL ')).map((l) => l.slice(5));
  const right = lines.filter((l) => l.startsWith('ok ')).length;
  for (const what of wrong) step.expect(what.slice(0, 160), 'wrong', false, 'both sides agree');
  if (!right && !wrong.length) step.note('emulated keyboard ended without a check, its last line', lines.map((l) => l.trim()).filter(Boolean).pop() || 'no output');
  for (const line of lines.filter((l) => /press to light|a loop's place/.test(l))) step.note('emulated keyboard', line.trim());
  step.expect('what the keyboard shows and the MC-420 does agree, checks', right + ' right, ' + wrong.length + ' wrong', played.code === 0 && right > 0 && !wrong.length, 'all of them');
  await step.ask('base_again', []);
}

async function lateBlocks(step) {
  if (!(await step.answers()).round_trip_hold.late_blocks) step.notMeasured('this build does not count late blocks');
  const minutes = LATE_MINUTES;
  const during = async (what, load) => {
    const before = await step.answers();
    let over = false;
    const loading = load ? (async () => { while (!over) await load(); })() : null;
    if (loading) loading.catch(() => {});
    await step.wait(step.seconds(minutes * 60));
    over = true;
    if (loading) await step.guarded(loading);
    const after = await step.answers();
    const count = after.round_trip_hold.late_blocks.count.map((c, k) => c - before.round_trip_hold.late_blocks.count[k]);
    step.expect('late blocks in ' + minutes + ' min, ' + what + ', over ' + after.round_trip_hold.late_blocks.over_us.join('/') + ' us', count.join('/'), after.round_trip_hold.silent_gaps === before.round_trip_hold.silent_gaps && after.xruns === before.xruns, 'no gap and no xrun with it');
    step.note('emptiest queue of the last minute, ' + what + ', frames', after.round_trip_hold.late_blocks.lowest_queue_of_the_minute);
  };
  await during('nothing going on');
  const page = await step.guarded(openPage(step.cfg.host));
  step.onEnd(() => page.close());
  await during('a page open');
  page.close();
  await during('commands over SSH', async () => { await step.ask('identity'); await step.wait(200); });
  await step.ask('wifi_wake');
  await step.wait(step.seconds(20));
  await during('Wi-Fi on');
}

async function replug(step) {
  const before = await step.answers();
  const pid = (await step.ask('identity')).pid;
  const card = before.instrument_playback;
  if (!card) step.notMeasured('the status names no instrument');
  const said = await step.detached('replug', [3, card], 30000);
  if (said.missing) step.notMeasured('the instrument ' + card + ' is not a USB card');
  const on = hostMs();
  let after = await step.answers();
  let earlier = after;
  for (const end = Date.now() + 20000; Date.now() < end;) {
    await step.wait(200);
    earlier = after;
    after = await step.answers();
    if (after.sample_clock.audio_samples > earlier.sample_clock.audio_samples) break;
  }
  const back = (hostMs() - on) / 1000;
  step.expect('instrument again', after.instrument_playback, after.instrument_playback === card, card);
  step.expect('sound runs again after the card is back, s', Number(back.toFixed(1)), after.sample_clock.audio_samples > earlier.sample_clock.audio_samples && back <= 2.5, 'at most 2.5');
  step.expect('xruns for one pull', after.xruns - before.xruns, after.xruns - before.xruns <= 10, 'at most 10');
  const pidNow = (await step.ask('identity')).pid;
  step.expect('same aloop', pidNow, pidNow === pid, pid);
  step.note('ALSA round trip, frames, before and after', before.alsa_roundtrip_samples + ', ' + after.alsa_roundtrip_samples);
}

async function comesBack(step, asked) {
  let now = null;
  let went = false;
  while (!(now && now.sample_clock.audio_samples / 48 < hostMs() - asked)) {
    if (hostMs() - asked > (went ? 180000 : 30000)) throw new Error(went ? 'the MC-420 did not come back in 180 s' : 'the MC-420 did not restart');
    now = await step.status();
    went = went || !now;
    await step.wait(100);
  }
  return (hostMs() - asked) / 1000;
}

const CABLE_OUT_SECONDS = 10;
const A_START_GIVES = (s) => JSON.stringify([s.input_recordable, s.input_levels, s.synth.engaged, s.loopers.content]);

async function cableOut(step) {
  const before = await step.answers();
  const pid = (await step.ask('identity')).pid;
  const out = Math.max(1, Math.round(step.seconds(CABLE_OUT_SECONDS) / 1000));
  const pulled = hostMs();
  await step.guarded(step.run.shell.start('cable', [out]));
  await step.wait((out + 3) * 1000);
  step.run.shell.close();
  const after = await step.answers();
  const share = (after.sample_clock.audio_samples - before.sample_clock.audio_samples) / 48 / (hostMs() - pulled);
  step.expect('sound played while the cable was out and after, share of the time', Number(share.toFixed(2)), share > 0.95 && share < 1.05, '1 within 0.05');
  for (const [what, more] of [['new xruns', after.xruns - before.xruns], ['stream reopens', after.audio_device.stall_reopens - before.audio_device.stall_reopens]]) step.expect(what, more, more === 0, 0);
  const pidNow = (await step.ask('identity')).pid;
  step.expect('same aloop', pidNow, pidNow === pid, pid);
}

async function powerCut(step) {
  const before = A_START_GIVES(await step.answers());
  const asked = hostMs();
  await step.guarded(step.run.shell.start('power_cut', []));
  const back = await comesBack(step, asked);
  step.expect('sound back by itself, s after the reset', Number(back.toFixed(1)), back <= 60, 'at most 60');
  step.run.shell.close();
  await step.wait(step.seconds(20));
  await step.guarded(step.run.refreshToken());
  const { said, s } = await identity(step);
  judgeStart(step, said);
  step.expect('capture xruns since the start', s.xruns_capture, s.xruns_capture === 0, 0);
  step.expect('inputs, levels, synth and loops as after the start before', A_START_GIVES(s), A_START_GIVES(s) === before, before);
}

async function boots(step) {
  for (let n = 1; n <= step.cfg.boots; n++) {
    const asked = hostMs();
    const sent = await step.command(process.execPath, [path.join(REPO, 'image/aloop-reboot.js'), '--host', step.cfg.host], { PI_TOKEN: step.run.token, PI_LOCK_FILE: step.cfg.lockFile, PI_LOCK_HOLDER: step.run.holder() });
    if (sent.code !== 0) throw new Error('the restart could not be sent');
    const back = await comesBack(step, asked);
    step.expect('boot ' + n + ': sound back, s after the request', Number(back.toFixed(1)), back <= 60, 'at most 60');
    step.run.shell.close();
    await step.wait(step.seconds(20));
    await step.guarded(step.run.refreshToken());
    const { said, s } = await identity(step);
    judgeStart(step, said);
    step.expect('capture xruns since the start', s.xruns_capture, s.xruns_capture === 0, 0);
    step.expect('stream reopens since the start', s.audio_device.stall_reopens, s.audio_device.stall_reopens === 0, 0);
    step.note('ALSA round trip, frames, and re-primes', s.alsa_roundtrip_samples + ', ' + s.audio_device.reprimes);
  }
}

const fixed = (minutes) => () => minutes;
const step = (id, item, kind, minutes, what, run, extra = {}) => ({ id, item, kind, what, run, minutes: fixed(minutes), limit: fixed(minutes * 1.5 + 2), ...extra });

const STEPS = [
  step('build', 20, 'read', 1, 'The status names the commit of the binary that runs', build),
  step('start', 18, 'read', 1, 'Kernel, prebuilt root, first audio block, firmware, services', start),
  step('devices', 18, 'read', 1, 'USB sound, USB MIDI, Wi-Fi, Bluetooth and graphics are there', devices),
  step('irq', 15, 'read', 1, 'USB interrupt threads at 90, off the audio cores', irq),
  step('firewall', 15, 'read', 1, 'Rules against SSH and reboot over Wi-Fi are loaded, a token exists', firewall),
  step('portal-idle', 16, 'read', 1, 'No wakeup of the page server with no page open', portalIdle),
  step('late-blocks', 49, 'read', 9, 'Late blocks with nothing going on, a page open, SSH commands and Wi-Fi on', lateBlocks, { onlyAsked: true }),
  step('display-still', 17, 'read', 1, 'Wakeups of the display threads with nothing playing', (s) => display(s, 3)),
  step('trip', 19, 'play', 1, 'From a synth key to its sound, before any loop', trip),
  step('page', 16, 'play', 12, 'A page open for ten minutes of play, and its beat against the sound', portalPage),
  step('first-loop', 19, 'play', 1, 'First loops start and end at the presses', firstLoop),
  step('display-playing', 17, 'play', 2, 'Wakeups of the display threads with a loop playing', displayPlaying),
  step('wifi', 19, 'play', 3, 'KO clock with Wi-Fi off, coming up and dropping', wifi),
  step('cycles', 20, 'play', 4, 'Cycles and instructions a block, with the powersave red check', cycles),
  step('hour', 19, 'play', 51, 'Four quiet loops and chords up to an hour of play', hour),
  step('trip-after', 19, 'play', 1, 'From a synth key to its sound after the hour', tripAfter),
  step('load-heat', 19, 'play', 8, 'Load and heat: idle, every part of BUILD and CLOUD running for five minutes, idle', loadHeat, { onlyAsked: true }),
  step('full-load', 50, 'play', 20, 'Every loop under a volume effect, every station part and eight-note chords for ten minutes, then CLEAR ALL by sound', fullLoad, { onlyAsked: true }),
  step('loop-dials', 51, 'play', 8, 'The seven dials of a held loop on twenty loops, for the whole loop and as moves that repeat, by sound', loopDials, { onlyAsked: true }),
  step('loop-undo', 51, 'play', 4, 'A long loop over a short one is erased and undone and is back in its place, with and without FROM THE TOP, by sound', loopUndo, { onlyAsked: true }),
  step('input-level', 46, 'play', 1, 'Input 2 at -12 and -6 dB while the EP-40 plays, and back to 0 dB', inputLevel),
  step('sender-lost', 47, 'play', 1, 'A sender whose link is lost while it holds STOP ALL lets go', senderLost),
  step('ko-start', 44, 'aloop', 3, 'How soon the EP-40 is in at the press that ends a first loop, at a quarter of its level', koStart, { silent: '1 s, four times', onlyAsked: true }),
  step('ko-sync', 50, 'aloop', 13, 'The EP-40 stays with the loop for ten minutes, with a loop under each volume effect, at a quarter of its level', koSync, { silent: '1 s', onlyAsked: true }),
  step('crash', 15, 'aloop', 1, 'kill -9 with three loops playing: sound and loops come back', crash, { silent: '1 s' }),
  step('hung', 15, 'aloop', 1, 'kill -STOP: the health check replaces aloop', hung, { silent: '5 s' }),
  step('start-depth', 49, 'aloop', 3, 'Five starts of aloop land at the same depth', startDepth, { silent: '1 s, five times', onlyAsked: true }),
  step('replug', 19, 'aloop', 1, 'The sound card is switched off for 3 s and comes back', replug, { silent: '5 s' }),
  step('service-stop', 15, 'aloop', 1, 'rc-service aloop stop for 18 s resets nothing and empties the pool', serviceStop, { silent: '20 s' }),
  step('smk-link', 60, 'aloop', 8, 'An emulated SMK-420 plays takes, mutes, erases and random gestures over its link, loses it, and both sides agree', smkLink, { onlyAsked: true }),
  step('cable-out', 60, 'play', 1, 'The network cable is pulled for 10 s while the sound runs', cableOut, { onlyAsked: true }),
  step('power-cut', 60, 'board', 2, 'The board is reset without a shutdown and comes back by itself as the same instrument', powerCut, { silent: '45 s', onlyAsked: true }),
  step('boot', 18, 'board', 2, 'The board restarts: times, root, no xrun at the start', boots, { silent: '45 s each', minutes: (cfg) => 2 * cfg.boots, limit: (cfg) => 5 * cfg.boots + 1 }),
];

const NEEDS_THE_USER = [
  '16: a phone joins ticker and gets the welcome page by itself; its page keeps the beat; Wi-Fi stays on while it is joined',
  '15: that phone holds the cut on its page and walks out of range: the loops are back within about four seconds',
  '15: from that phone or a laptop on ticker, SSH and the reboot are refused and tcp/9401 asks for the token (firewall only reads the rules)',
  '17: an HDMI screen or the Matrix Orbital plugged in, then display-still and display-playing; a light sensor on the glass for the beat itself; five replugs while it plays',
  '19: kit rolls at full level (loud), and the soft-knee counter during a loud set',
  '19: a second Link device for the delay of a phase set',
  '15: the network cable pulled while the board starts (restart after about 115 s)',
  '19: before trip-after, the EP-40 turned down: our clock starts its pattern and it plays into the input',
];

const LEFT_OUT = [
  '15: a forced soft lockup: no kernel fragment of ours builds test_lockup, so nothing can force one without another kernel',
  '15, 18: temperature over 20 minutes, boot without the prebuilt root: measured on 2026-12-23 (docs/measurements-archive.md)',
  '20: pi-lane once --print: its jam piles up 20 loud loops and leaves the dials moved; cycles reads the same counters and does the red check',
  '20: the poller holds REBOOT while the lock is held: test host-tests, tools/netboot/check-reboot-waits.cjs',
  'never: bootloader flash, Prime test, matrix_orbital_baud, joining the Wi-Fi of the MC-420 from the lab computer',
];

module.exports = { STEPS, NEEDS_THE_USER, LEFT_OUT, threadCosts, expandCores, takeByEar, loopsByEar };
