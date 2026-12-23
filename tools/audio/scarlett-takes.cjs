#!/usr/bin/env node
const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');
const { BorrowedRig, status, sleep, SYNTH_BUTTON, INPUT_PADS } = require('./borrowed-rig.cjs');
const { record } = require('./scarlett-capture.cjs');

const opts = Object.fromEntries(process.argv.slice(2).map((a) => {
  const [k, v] = a.replace(/^--/, '').split('=');
  return [k, v === undefined ? '1' : v];
}));
if (!opts.out || !['clicks', 'probes', 'radio'].includes(opts.mode)) {
  console.error('usage: node tools/audio/scarlett-takes.cjs --out=<dir> --mode=clicks|probes|radio [--host=192.168.137.132] [--level=40] [--probe=40] [--rounds=8] [--radio-off="<command that takes the seconds>"] [--seconds=5,30]');
  process.exit(2);
}
const host = opts.host || '192.168.137.132';
const out = path.resolve(opts.out);
const level = Number(opts.level || 40);
const rounds = Number(opts.rounds || 8);
const PROBE_NOTE = 97;
const LOOP_NOTES = [[48, 55], [64], [60], [67]];
const radioOffSeconds = (opts.seconds || '5,30').split(',').map(Number);

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const events = fs.openSync(path.join(out, 'events.jsonl'), 'w');
  const tele = fs.openSync(path.join(out, 'tele.jsonl'), 'w');
  const mark = (tag, extra) => fs.writeSync(events, JSON.stringify({ t: Date.now(), tag, ...extra }) + '\n');
  const rig = await BorrowedRig.open({ host, journal: path.join(out, 'journal.jsonl'), onHands: (n) => { mark('hands', { n }); console.log('SOMEBODY PLAYS (' + n + ')'); } });
  if (opts.mode !== 'radio') await rig.quietInput().then(() => rig.stopClockPlayer()).catch(async (e) => { await rig.giveBack(); throw e; });
  const masterClipsBefore = rig.latest.knee ? rig.latest.knee.master_would_clip : 0;
  const capture = record(out, opts.target);
  rig.startedProcess(capture.pid);
  const logging = setInterval(() => fs.writeSync(tele, JSON.stringify({ t: Date.now(), j: JSON.stringify(rig.latest) }) + '\n'), 500);
  const show = async (at) => {
    const j = await status(host);
    const s = { loops: j.pool.active_loopers, content: j.loopers.content, recording: j.loopers.rec, lengths: j.loopers.wraplen.slice(0, 4), written: j.loopers.writeidx[0], xruns: [j.xruns, j.xruns_capture, j.xruns_playback], gaps: j.round_trip_hold.silent_gaps, skipped: j.skipped_frames, trip: j.alsa_roundtrip_samples, radio: j.ble_midi.radio, late: j.synth.late, events: j.midi.events, injected: j.midi.injected };
    mark('state', { at, s });
    console.log(at, JSON.stringify(s));
    return j;
  };
  const act = async (tag, press) => { mark(tag); await press(); };
  const rest = (ms) => sleep(ms + Math.random() * 500);
  const probes = async (seconds) => {
    await rig.pluckSynth();
    for (const end = Date.now() + seconds * 1000; Date.now() < end;) {
      mark('probe', { phase: 0 });
      rig.send([0x91, PROBE_NOTE, Number(opts['probe-level'] || 60)]);
      await sleep(120);
      rig.send([0x81, PROBE_NOTE, 0]);
      await rest(850);
    }
  };
  const synthOn = async () => { if (!rig.latest.synth.engaged) { await rig.shifted(SYNTH_BUTTON); await sleep(1200); } };
  let failure = null;
  try {
    await sleep(1500);
    await show('start');
    if (opts.mode === 'clicks') {
      for (const pad of INPUT_PADS) { await rig.press(pad); await sleep(300); }
      await synthOn();
      for (const [loop, chord] of LOOP_NOTES.entries()) {
        for (const key of chord) rig.send([0x91, key, level]);
        await sleep(700);
        await rig.startLoop(loop);
        await sleep(loop ? 1900 : 3900);
        await rig.finishLoop(loop);
        await sleep(2500);
        for (const key of chord) rig.send([0x81, key, 0]);
        await sleep(1500);
      }
      await show('four loops');
      await sleep(8000);
      for (let n = 0; n < rounds; n++) {
        await act('erase', () => rig.press(3 + (n % 3), 1150));
        await rest(1300);
        if (!n) await show('erased');
        await act('undo-erase', () => rig.shifted(0x5b));
        await rest(2300);
        if (!n) await show('erase undone');
      }
      for (let n = 0; n < rounds; n++) {
        await act('clear', () => rig.clearOwn());
        await rest(1300);
        if (!n) await show('cleared');
        await act('undo-clear', () => rig.shifted(0x5b));
        await rest(2300);
        if (!n) await show('clear undone');
      }
      await show('end of the clicks');
      await act('last-clear', () => rig.clearOwn());
      await sleep(2500);
    }
    if (opts.mode === 'probes') await synthOn();
    if (opts.mode !== 'radio') await probes(Number(opts.probe || 40));
    if (opts.mode === 'radio') for (const seconds of radioOffSeconds) {
      const armed = Date.now();
      await act('arm', () => rig.startLoop(0));
      await sleep(3000);
      await show('recording');
      mark('radio-off', { seconds });
      const off = spawn('sh', ['-c', opts['radio-off'] + ' ' + seconds], { stdio: ['ignore', 'pipe', 'inherit'] });
      let said = '';
      off.stdout.on('data', (d) => { said += d; });
      const ended = new Promise((r) => off.on('close', r));
      await sleep(seconds * 500);
      await show('radio off, half way');
      await ended;
      console.log(said.trim());
      const on = Date.now();
      let j = await status(host);
      while (!(j && j.ble_midi.links) && Date.now() - on < 60000) { await sleep(100); j = await status(host); }
      mark('keyboard-back', { after: Date.now() - on, links: j.ble_midi.links });
      console.log('keyboard', j.ble_midi.links ? 'back ' + (Date.now() - on) + ' ms after the radio' : 'NOT back a minute after the radio');
      await sleep(1500);
      await show('still recording');
      const finished = Date.now();
      await act('finish', () => rig.finishLoop(0));
      await sleep(4000);
      const s = await show('finished');
      console.log('take: pressed', finished - armed, 'ms apart, loop', (s.loopers.wraplen[0] / 48).toFixed(1), 'ms');
      await sleep(4000);
      await act('clear', () => rig.clearOwn());
      await sleep(2500);
    }
  } catch (e) { failure = e; }
  await show('end').catch(() => {});
  clearInterval(logging);
  await capture.stop({ host, mode: opts.mode, level });
  console.log(rig.inputDuringTake());
  const clips = rig.latest.knee ? rig.latest.knee.master_would_clip - masterClipsBefore : 0;
  if (clips > 0) console.log('TOO LOUD: ' + clips + ' samples would have clipped');
  if (failure) console.log('STOPPED: ' + failure.message);
  const unlike = await rig.giveBack();
  console.log('SESSION_DONE ' + out + ' ' + ((Date.now() - capture.capStart) / 1000).toFixed(1) + ' s');
  process.exit(failure || unlike ? 1 : 0);
})().catch((e) => { console.error('SESSION_FAIL ' + e.message); process.exit(e.exitCode || 1); });
