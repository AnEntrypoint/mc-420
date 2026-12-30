const { spawn } = require('child_process');
const dgram = require('dgram');
const fs = require('fs');
const net = require('net');
const { openPage } = require('./portal-page.cjs');
const { pressTimes } = require('../press-times.cjs');

const SHIFT = 0x62;
const SYNTH_BUTTON = 69;
const LIVE_BUTTON = 64;
const SHELF_FAMILY_PADS = [39, 31, 23, 15];
const SOUNDS_IN_A_FAMILY = 16;
const SHELF_ROWS = 4;
const FIRST_SOUND_NUMBER = 25;
const PSYDUB_DEEP_REST = FIRST_SOUND_NUMBER + SOUNDS_IN_A_FAMILY + 1;
const NOT_ON_THE_SHELF = 0xff;
const INPUT_PADS = [14, 22];
const LEVEL_KNOB = 48;
const CLOCK_PLAYER_INPUT = 1;
const QUARTER_LEVEL = [1, 0, 32];
const LEVEL_AT_UNITY = 0.5;
const FIRST_LOOP_PAD = 2;
const LOOPS_IN_A_ROW = 4;
const PADS_IN_A_ROW = 8;
const loopPad = (loop) => FIRST_LOOP_PAD + Math.floor(loop / LOOPS_IN_A_ROW) * PADS_IN_A_ROW + loop % LOOPS_IN_A_ROW;
const AUTOMATION_PAD = 7;
const METRONOME_PAD = 15;
const DUB_BUTTON = 67;
const CLEAR_ALL_BUTTON = 0x5b;
const ERASE_HOLD_MS = pressTimes.kLoopEraseMs + 300;
const LOOK_EVERY_MS = 50;
const FRESH_FRAME_MS = 250;
const ATTEMPTS = 5;
const QUIET_INPUT_PEAK = 0.01;
const QUIET_INPUT_SECONDS = 6;
const INPUT_NOT_QUIET = 4;
const SYNTH_DIAL_PAGE = 5;
const SYNTH_DIALS = [{ name: 'CONTOUR', cc: 57, dial: 6 }, { name: 'SPACE', cc: 53, dial: 7 }, { name: 'CUTOFF', cc: 54, dial: 4 }];const DIAL_CCS = [48, 49, 50, 51, 54, 55, 57, 53];
const DUB_PAGE = 0;
const STATION_TAPS = { 0: { pad: 67 }, 1: { pad: 67, shift: true }, 2: { pad: 68 }, 3: { pad: 68, shift: true }, 4: { pad: 69 } };
const STATION_HOLDS = { 8: 68, 9: 69 };
const HALF_A_KNOB_STEP = 0.5 / 127 + 1 / 65535;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function ask(host, payload = 'status', port = 4445, waitMs = 1500) {
  return new Promise((resolve) => {
    const s = dgram.createSocket('udp4');
    const finish = (text) => { clearTimeout(t); s.close(); resolve(text); };
    const t = setTimeout(() => finish(''), waitMs);
    s.on('message', (m) => finish(m.toString()));
    s.on('error', () => finish(''));
    s.send(payload, port, host);
  });
}

async function status(host) {
  const text = await ask(host);
  try { return JSON.parse(text); } catch { return null; }
}

function connect(host) {
  return new Promise((resolve, reject) => {
    const sock = net.connect({ host, port: 9401 }, () => {
      if (process.env.PI_TOKEN) sock.write(process.env.PI_TOKEN + '\n');
      resolve(sock);
    });
    sock.setNoDelay(true);
    sock.on('error', reject);
  });
}

const records = (s, loop) => Boolean((s.loopers.rec >> loop) & 1);
const isEmpty = (s, loop) => !(((s.loopers.rec | s.loopers.content) >> loop) & 1);
const loopsInUse = (s) => s.loopers.stateflags.flatMap((_, loop) => (isEmpty(s, loop) ? [] : [loop]));

const START_STOP_PAD = 87;
const NOT_STOPPED = 'the EP-40 does not stay stopped';

async function tapStartStop(host, times) {
  const sock = await connect(host);
  sock.on('error', () => {});
  for (let k = 0; k < times; k++) {
    sock.write(Buffer.from([0x90, START_STOP_PAD, 127]));
    await sleep(30);
    sock.write(Buffer.from([0x80, START_STOP_PAD, 0]));
    await sleep(60);
  }
  sock.end();
}

async function answering(host, ms = 90000) {
  for (const end = Date.now() + ms; Date.now() < end; await sleep(200)) {
    const s = await status(host);
    if (s) return s;
  }
  throw new Error('the MC-420 does not answer');
}

async function clockPlayerStill(host, { known = false, given = () => false } = {}) {
  let s = await answering(host);
  let sure = known;
  for (let k = 0; k < 3 && !given() && s.midi_clock && s.midi_clock.outputs && (s.midi_clock.plays || !sure); k++) {
    await tapStartStop(host, s.midi_clock.plays ? 1 : 2);
    await sleep(1500);
    s = await answering(host);
    sure = !s.midi_clock.plays;
  }
  if (s.midi_clock && s.midi_clock.plays) return NOT_STOPPED;
  let loudest = 0;
  for (const end = Date.now() + 3000; Date.now() < end; await sleep(100)) loudest = Math.max(loudest, ((await answering(host)).audio_peak || {}).in || 0);
  return loudest < QUIET_INPUT_PEAK ? null : 'something plays into the input with the EP-40 stopped, peak ' + loudest;
}

class BorrowedRig {
  static async open({ host, journal, onHands = () => {} }) {
    const start = await status(host);
    if (!start) throw new Error('the MC-420 does not answer');
    if (start.loopers.content === undefined || start.midi.injected === undefined) throw new Error('this MC-420 runs a build from before loopers.content and midi.injected');
    if (loopsInUse(start).length) throw new Error('there are loops on the MC-420: not touching them');
    const rig = new BorrowedRig();
    Object.assign(rig, { host, onHands, hands: 0, latest: start, first: start, watching: true, loudestInput: 0, inputLooks: 0 });
    rig.journal = fs.openSync(journal, 'w');
    rig.note({ inputs: start.input_recordable, synth: start.synth.engaged });
    rig.keeper = spawn(process.execPath, [__filename, '--put-back', journal, host], { detached: true, stdio: ['pipe', 'inherit', 'inherit'] });
    rig.keeperEnded = new Promise((r) => rig.keeper.on('close', r));
    rig.keeper.stdin.on('error', () => {});
    rig.sock = await connect(host);
    rig.sock.on('error', () => {});
    rig.watch = rig.look();
    return rig;
  }

  note(entry) { fs.writeSync(this.journal, JSON.stringify(entry) + '\n'); }

  handsIn(s) {
    return s.midi.events - s.midi.injected - (this.first.midi.events - this.first.midi.injected);
  }

  async look() {
    let surplusBefore = 0;
    while (this.watching) {
      const s = await status(this.host);
      if (s) {
        this.latest = s;
        this.loudestInput = Math.max(this.loudestInput, s.audio_peak ? s.audio_peak.in : 0);
        this.inputLooks++;
        const hands = this.handsIn(s);
        if (hands > 0 && surplusBefore > 0 && !this.hands) { this.hands = hands; this.onHands(hands); }
        surplusBefore = hands;
      }
      await sleep(LOOK_EVERY_MS);
    }
  }

  async stopClockPlayer() {
    const noisy = await clockPlayerStill(this.host, { given: () => this.hands });
    if (noisy) throw Object.assign(new Error(noisy), { exitCode: INPUT_NOT_QUIET });
    await this.connectAgain();
    console.log('the EP-40 is held stopped until its start/stop pad is pressed or aloop starts again');
  }

  async quietInput(seconds = QUIET_INPUT_SECONDS) {
    if (!this.latest.audio_peak) throw new Error('this MC-420 does not say how loud its input is');
    this.loudestInput = 0;
    this.inputLooks = 0;
    for (const end = Date.now() + seconds * 1000; Date.now() < end && this.loudestInput < QUIET_INPUT_PEAK; await sleep(LOOK_EVERY_MS));
    if (!this.inputLooks) throw new Error('the MC-420 stopped answering while its input was checked');
    if (this.loudestInput < QUIET_INPUT_PEAK) return;
    const dbfs = (peak) => (20 * Math.log10(peak)).toFixed(0) + ' dBFS';
    throw Object.assign(new Error('something plays into the input: heard ' + dbfs(this.loudestInput) + ', a take needs less than ' + dbfs(QUIET_INPUT_PEAK) + '. Stop it or turn it down (the EP-40 starts by itself with our clock), then run this again'), { exitCode: INPUT_NOT_QUIET });
  }

  pluckSynth() { return this.turnSynth({ CONTOUR: 0, SPACE: 0 }); }

  async chooseShelfSound(number) {
    const page = await openPage(this.host).catch((e) => { throw new Error('the synth sound cannot be read (' + e.message + '): not choosing one'); });
    try {
      const dials = await synthDials(page);
      if (!dials) throw new Error('the synth dials cannot be read: not choosing a sound');
      const was = page.chosenSound();
      if (was === number) return;
      if (was === NOT_ON_THE_SHELF) throw new Error('the chosen synth sound is not on the shelf and could not be chosen again: not choosing another');
      this.note({ sound: was, dials });
      if (!(await pickShelfSound(page, (bytes) => this.send(bytes), number))) throw new Error('the synth sound did not arrive');
    } finally { page.close(); }
  }

  async turnSynth(to) {
    const page = await openPage(this.host).catch((e) => { throw new Error('the synth dials cannot be read (' + e.message + '): not turning them'); });
    try {
      const was = await synthDials(page);
      if (!was) throw new Error('the synth dials cannot be read: not turning them');
      this.note({ dials: was });
      const wanted = SYNTH_DIALS.map(({ name }, n) => to[name] ?? was[n]);
      for (const { name, cc } of SYNTH_DIALS) if (name in to) for (const value of [1, 0, Math.round(to[name] * 127)]) this.send([0xb0, cc, value]);
      if (!(await dialsReach(page, wanted))) throw new Error('the synth dials did not arrive');
    } finally { page.close(); }
  }

  async rememberStation() {
    const page = await openPage(this.host).catch((e) => { throw new Error('the station dials cannot be read (' + e.message + '): not turning them'); });
    const start = await new StationDials(page, () => {}).shown();
    page.close();
    if (!STATION_TAPS[start]) throw new Error('the dials are not on a station: not turning them');
    this.note({ station: start });
    this.stationKnown = true;
  }

  async raiseStations(moves) {
    if (!this.stationKnown) throw new Error('the station was not read first: not turning its dials');
    const page = await openPage(this.host).catch((e) => { throw new Error('the station dials cannot be read (' + e.message + '): not turning them'); });
    try {
      const stations = new StationDials(page, (bytes) => this.send(bytes));
      for (const { page: at, to } of moves) {
        await stations.onPage(at, async () => {
          const was = Object.fromEntries(Object.keys(to).map((dial) => [dial, page.dial(dial)]));
          this.note({ turned: { page: at, was } });
          if (!(await stations.turnTo(to))) throw new Error('the dials of page ' + at + ' did not arrive');
        });
      }
    } finally { page.close(); }
  }

  inputDuringTake() {
    return (this.loudestInput < QUIET_INPUT_PEAK ? 'INPUT QUIET' : 'INPUT NOT QUIET') + ' during the take, peak ' + this.loudestInput;
  }

  send(bytes) {
    if (this.hands) throw new Error('somebody is playing: no more presses');
    this.note({ b: bytes });
    this.sock.write(Buffer.from(bytes));
  }

  async press(note, holdMs = 60) {
    this.send([0x90, note, 127]);
    await sleep(holdMs);
    this.send([0x80, note, 0]);
  }

  async shifted(note) {
    this.send([0x90, SHIFT, 127]);
    await sleep(150);
    await this.press(note);
    await sleep(150);
    this.send([0x80, SHIFT, 0]);
  }

  async turnInputLevel(input, places) {
    const levels = (await answering(this.host)).input_levels;
    if (!levels) throw new Error('this MC-420 has no input levels');
    this.note({ level: { input, was: levels[input] } });
    this.send([0x90, INPUT_PADS[input], 127]);
    await sleep(100);
    for (const place of places) this.send([0xb0, LEVEL_KNOB, place]);
    await sleep(100);
    this.send([0x80, INPUT_PADS[input], 0]);
    await sleep(300);
    return (await answering(this.host)).input_levels;
  }

  localPort() { return this.sock.localPort; }

  async connectAgain() {
    this.sock.destroy();
    this.sock = await connect(this.host);
    this.sock.on('error', () => {});
    for (const off of heldNotes(readJournal(this.journalPath()))) this.send(off);
  }

  async startLoop(loop) {
    if (!isEmpty(await status(this.host), loop)) throw new Error('loop ' + (loop + 1) + ' is not empty');
    this.note({ loop });
    await this.press(loopPad(loop));
  }

  async finishLoop(loop) { await this.press(loopPad(loop)); }

  async setVolumeEffects(loop, to) {
    const held = [AUTOMATION_PAD, loopPad(loop), SHIFT];
    for (const pad of held) { this.send([0x90, pad, 127]); await sleep(80); }
    for (const [dial, v] of Object.entries(to)) for (const value of [1, 0, Math.round(v * 127)]) this.send([0xb0, DIAL_CCS[dial], value]);
    await sleep(80);
    for (const pad of held.reverse()) { this.send([0x80, pad, 0]); await sleep(40); }
  }

  async holdLoops(loops, work) {
    const pads = loops.map(loopPad);
    for (const pad of pads) { this.send([0x90, pad, 127]); await sleep(20); }
    await work((dial, v) => this.send([0xb0, DIAL_CCS[dial], v]));
    for (const pad of pads.reverse()) { this.send([0x80, pad, 0]); await sleep(20); }
  }

  setLoops(loops, dial, v) {
    return this.holdLoops(loops, async (turn) => {
      this.send([0x90, SHIFT, 127]);
      await sleep(80);
      for (const value of [1, 0, v]) turn(dial, value);
      await sleep(80);
      this.send([0x80, SHIFT, 0]);
      await sleep(40);
    });
  }

  async eraseLoop(loop) { await this.press(loopPad(loop), ERASE_HOLD_MS); }
  async undo() { await this.shifted(CLEAR_ALL_BUTTON); }

  async fromTheTop() {
    this.send([0x90, DUB_BUTTON, 127]);
    await sleep(150);
    await this.press(METRONOME_PAD);
    await sleep(100);
    this.send([0x80, DUB_BUTTON, 0]);
  }

  async clearOwn() {
    const own = new Set(ownLoops(readJournal(this.journalPath())));
    const others = loopsInUse(await status(this.host)).filter((l) => !own.has(l));
    if (others.length) throw new Error('loops that are not ours: no clear-all');
    await this.press(CLEAR_ALL_BUTTON);
  }

  journalPath() { return fs.readlinkSync('/proc/self/fd/' + this.journal); }

  startedProcess(pid) { this.note({ pid }); }

  async giveBack() {
    this.watching = false;
    await this.watch;
    this.sock.end();
    this.keeper.stdin.end();
    return this.keeperEnded;
  }
}

class StationDials {
  constructor(page, send) { Object.assign(this, { page, send }); }

  async shown() {
    for (const end = Date.now() + 3000; Date.now() < end && this.page.dialPage() === null; await sleep(LOOK_EVERY_MS));
    await sleep(FRESH_FRAME_MS);
    return this.page.dialPage();
  }

  async shows(at) {
    for (const end = Date.now() + 3000; Date.now() < end; await sleep(LOOK_EVERY_MS)) if (this.page.dialPage() === at) return void await sleep(FRESH_FRAME_MS);
    throw new Error('page ' + at + ' of the dials does not come up');
  }

  async select(at) {
    if ((await this.shown()) === at) return;
    const { pad, shift } = STATION_TAPS[at];
    if (shift) this.send([0x90, SHIFT, 127]);
    this.send([0x90, pad, 127]);
    this.send([0x80, pad, 0]);
    if (shift) this.send([0x80, SHIFT, 0]);
    await this.shows(at);
  }

  async onPage(at, work) {
    if (!STATION_HOLDS[at]) { await this.select(at); return work(); }
    await this.select(DUB_PAGE);
    this.send([0x90, STATION_HOLDS[at], 127]);
    try {
      await this.shows(at);
      return await work();
    } finally {
      this.send([0x80, STATION_HOLDS[at], 0]);
      await sleep(FRESH_FRAME_MS);
    }
  }

  async turnTo(wanted) {
    const there = () => Object.entries(wanted).every(([dial, v]) => Math.abs(this.page.dial(dial) - v) <= HALF_A_KNOB_STEP);
    for (let k = 0; k < ATTEMPTS; k++) {
      for (const [dial, v] of Object.entries(wanted)) for (const value of [1, 0, Math.round(v * 127)]) this.send([0xb0, DIAL_CCS[dial], value]);
      for (const end = Date.now() + 1500; Date.now() < end; await sleep(LOOK_EVERY_MS)) if (there()) return true;
    }
    return false;
  }
}

async function stationsBack(host, sock, start, turned) {
  const page = await openPage(host).catch(() => null);
  if (!page) return ['the station dials cannot be read back'];
  const wrong = [];
  const stations = new StationDials(page, (bytes) => sock.write(Buffer.from(bytes)));
  try {
    for (const { page: at, was } of turned) {
      const back = await stations.onPage(at, () => stations.turnTo(was)).catch(() => false);
      if (!back) wrong.push('dials ' + Object.keys(was).map((d) => Number(d) + 1).join(', ') + ' of page ' + at + ' are not as they were');
    }
    await stations.select(start).catch(() => wrong.push('the station is not the one that was selected'));
  } finally { page.close(); }
  return wrong;
}

async function shown(reached, ms = 3000) {
  for (const end = Date.now() + ms; Date.now() < end; await sleep(LOOK_EVERY_MS)) if (reached()) return true;
  return reached();
}

async function pickShelfSound(page, send, number) {
  const at = number - FIRST_SOUND_NUMBER;
  const family = Math.floor(at / SOUNDS_IN_A_FAMILY), place = at % SOUNDS_IN_A_FAMILY;
  const pad = loopPad((SHELF_ROWS - Math.floor(place / LOOPS_IN_A_ROW)) * LOOPS_IN_A_ROW + place % LOOPS_IN_A_ROW);
  const press = async (note) => {
    send([0x90, note, 127]);
    await sleep(60);
    send([0x80, note, 0]);
    await sleep(60);
  };
  send([0x90, LIVE_BUTTON, 127]);
  try {
    if (!(await shown(() => page.shelfFamily() !== NOT_ON_THE_SHELF))) return false;
    await press(SHELF_FAMILY_PADS[family]);
    if (!(await shown(() => page.shelfFamily() === family))) return false;
    await press(pad);
    return await shown(() => page.chosenSound() === number);
  } finally { send([0x80, LIVE_BUTTON, 0]); }
}

async function soundBack(host, sock, number) {
  const page = await openPage(host).catch(() => null);
  if (!page) return 'the synth sound cannot be read back';
  try {
    await synthDials(page);
    if (page.chosenSound() === number) return null;
    return (await pickShelfSound(page, (bytes) => sock.write(Buffer.from(bytes)), number)) ? null : 'the synth sound is not the one that was chosen';
  } finally { page.close(); }
}

async function synthDials(page) {
  for (const end = Date.now() + 5000; Date.now() < end; await sleep(LOOK_EVERY_MS)) if (page.dialPage() === SYNTH_DIAL_PAGE) { await sleep(FRESH_FRAME_MS); return SYNTH_DIALS.map(({ dial }) => page.dial(dial)); }
  return null;
}

const sameDials = (read, wanted) => Boolean(read) && read.every((v, k) => Math.abs(v - wanted[k]) <= HALF_A_KNOB_STEP);

async function dialsReach(page, wanted) {
  for (const end = Date.now() + 3000; Date.now() < end; await sleep(LOOK_EVERY_MS)) if (sameDials(await synthDials(page), wanted)) return true;
  return false;
}

async function dialsBack(host, sock, wanted, synthGesture) {
  const page = await openPage(host).catch(() => null);
  if (!page) return 'the synth dials cannot be read back';
  try {
    if ((await new StationDials(page, () => {}).shown()) !== SYNTH_DIAL_PAGE) await synthGesture();
    if (!(await synthDials(page))) return 'the knobs do not come back to the synth: its dials were left alone';
    for (let k = 0; k < ATTEMPTS; k++) {
      for (const [n, { cc }] of SYNTH_DIALS.entries()) for (const value of [1, 0, Math.round(wanted[n] * 127)]) sock.write(Buffer.from([0xb0, cc, value]));
      if (await dialsReach(page, wanted)) return null;
    }
    const read = await synthDials(page);
    return SYNTH_DIALS.map(({ name }, k) => name + ' was ' + wanted[k].toFixed(3) + ', reads ' + (read ? read[k].toFixed(3) : 'nothing')).join(', ');
  } finally { page.close(); }
}

function readJournal(path) {
  return fs.readFileSync(path, 'utf8').split('\n').filter(Boolean).map((l) => JSON.parse(l));
}

const ownLoops = (entries) => [...new Set(entries.filter((e) => e.loop !== undefined).map((e) => e.loop))];

function heldNotes(entries) {
  const held = new Map();
  for (const { b } of entries) {
    if (!b || (b[0] & 0xe0) !== 0x80) continue;
    const key = (b[0] & 15) + ':' + b[1];
    if ((b[0] & 0xf0) === 0x90 && b[2] > 0) held.set(key, [0x80 | (b[0] & 15), b[1], 0]);
    else held.delete(key);
  }
  return [...held.values()];
}

const placesFor = (level) => (Math.abs(level - LEVEL_AT_UNITY) < 0.002 ? [1, 0, 64] : level < LEVEL_AT_UNITY ? [1, 0, Math.round(level * 127)] : [1, 0, 64, Math.round(level * 127)]);

async function levelsBack(host, sock, turned) {
  const wrong = [];
  for (const { input, was } of turned.filter((t, k) => turned.findIndex((o) => o.input === t.input) === k)) {
    let now = (await answering(host)).input_levels[input];
    for (let k = 0; k < ATTEMPTS && Math.abs(now - was) > HALF_A_KNOB_STEP; k++) {
      sock.write(Buffer.from([0x90, INPUT_PADS[input], 127]));
      await sleep(100);
      for (const place of placesFor(was)) sock.write(Buffer.from([0xb0, LEVEL_KNOB, place]));
      await sleep(100);
      sock.write(Buffer.from([0x80, INPUT_PADS[input], 0]));
      await sleep(300);
      now = (await answering(host)).input_levels[input];
    }
    if (Math.abs(now - was) > HALF_A_KNOB_STEP) wrong.push('the level of input ' + (input + 1) + ' was ' + was + ', reads ' + now);
  }
  return wrong;
}

async function putBack(journal, host) {
  const entries = readJournal(journal);
  const before = entries[0];
  for (const { pid } of entries) if (pid) try { process.kill(pid, 'SIGINT'); } catch {}
  if (!entries.some((e) => e.b)) return [];
  const until = Date.now() + 120000;
  let s = await status(host);
  while (!s && Date.now() < until) { await sleep(500); s = await status(host); }
  if (!s) return ['the MC-420 did not answer for two minutes'];
  const sock = await connect(host);
  sock.on('error', () => {});
  const press = async (note, holdMs = 60) => {
    sock.write(Buffer.from([0x90, note, 127]));
    await sleep(holdMs);
    sock.write(Buffer.from([0x80, note, 0]));
    await sleep(400);
  };
  const synthGesture = async () => {
    sock.write(Buffer.from([0x90, SHIFT, 127]));
    await sleep(150);
    await press(SYNTH_BUTTON);
    sock.write(Buffer.from([0x80, SHIFT, 0]));
    await sleep(600);
  };
  for (const off of heldNotes(entries)) sock.write(Buffer.from(off));
  await sleep(300);
  const synthTurned = entries.find((e) => e.dials);
  const chosen = entries.find((e) => e.sound !== undefined);
  const soundWrong = chosen ? await soundBack(host, sock, chosen.sound) : null;
  const dialsWrong = synthTurned ? await dialsBack(host, sock, synthTurned.dials, synthGesture) : null;
  const station = entries.find((e) => e.station !== undefined);
  const wrong = station ? await stationsBack(host, sock, station.station, entries.filter((e) => e.turned).map((e) => e.turned)) : [];
  wrong.push(...await levelsBack(host, sock, entries.filter((e) => e.level).map((e) => e.level)));
  for (const loop of ownLoops(entries)) {
    for (let k = 0; k < ATTEMPTS && !isEmpty(s = (await status(host)) || s, loop); k++) {
      if (records(s, loop)) {
        await press(loopPad(loop));
        for (let w = 0; w < 100 && records((s = (await status(host)) || s), loop); w++) await sleep(100);
        await sleep(500);
      }
      if (!isEmpty(s, loop)) await press(loopPad(loop), ERASE_HOLD_MS);
    }
    if (!isEmpty(s = (await status(host)) || s, loop)) wrong.push('loop ' + (loop + 1) + ' is still there');
  }
  for (const [input, pad] of INPUT_PADS.entries()) {
    const touched = entries.some((e) => e.b && e.b[0] === 0x90 && e.b[1] === pad);
    for (let k = 0; touched && k < ATTEMPTS && (s = (await status(host)) || s).input_recordable[input] !== before.inputs[input]; k++) await press(pad);
    if (touched && s.input_recordable[input] !== before.inputs[input]) wrong.push('input ' + (input + 1) + ' is not as it was');
  }
  if (soundWrong) wrong.push(soundWrong);
  if (dialsWrong) wrong.push(dialsWrong);
  const synthTouched = Boolean(synthTurned) || entries.some((e) => e.b && e.b[0] === 0x90 && e.b[1] === SYNTH_BUTTON);
  for (let k = 0; synthTouched && k < ATTEMPTS && (s = (await status(host)) || s).synth.engaged !== before.synth; k++) await synthGesture();
  if (synthTouched && s.synth.engaged !== before.synth) wrong.push('the synth is not as it was');
  sock.end();
  return wrong;
}

if (require.main === module && process.argv[2] === '--put-back') {
  for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, () => {});
  process.stdin.resume();
  process.stdin.on('error', () => {});
  process.stdin.on('close', async () => {
    const wrong = await putBack(process.argv[3], process.argv[4]).catch((e) => [e.message]);
    try { console.log(wrong.length ? 'NOT PUT BACK: ' + wrong.join('; ') : 'PUT BACK: own loops, notes, inputs, synth and its dials are as they were'); } catch {}
    process.exit(wrong.length ? 1 : 0);
  });
}

module.exports = { PSYDUB_DEEP_REST, START_STOP_PAD, CLOCK_PLAYER_INPUT, QUARTER_LEVEL, BorrowedRig, ask, status, connect, tapStartStop, clockPlayerStill, NOT_STOPPED, sleep, isEmpty, loopsInUse, SHIFT, SYNTH_BUTTON, INPUT_PADS, QUIET_INPUT_PEAK, INPUT_NOT_QUIET };
