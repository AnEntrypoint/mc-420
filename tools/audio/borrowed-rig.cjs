const { spawn } = require('child_process');
const dgram = require('dgram');
const fs = require('fs');
const net = require('net');

const SHIFT = 0x62;
const SYNTH_BUTTON = 69;
const INPUT_PADS = [14, 22];
const FIRST_LOOP_PAD = 2;
const LOOP_HOLDS_AUDIO = 4;
const LOOP_RECORDS = 8;
const ERASE_HOLD_MS = 1200;
const LOOK_EVERY_MS = 50;
const ATTEMPTS = 5;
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

const loopFlags = (s, loop) => s.loopers.stateflags[loop];
const isEmpty = (s, loop) => !(loopFlags(s, loop) & (LOOP_HOLDS_AUDIO | LOOP_RECORDS));
const loopsInUse = (s) => s.loopers.stateflags.flatMap((_, loop) => (isEmpty(s, loop) ? [] : [loop]));

class BorrowedRig {
  static async open({ host, journal, onHands = () => {} }) {
    const start = await status(host);
    if (!start) throw new Error('the MC-420 does not answer');
    if (loopsInUse(start).length) throw new Error('there are loops on the MC-420: not touching them');
    const rig = new BorrowedRig();
    Object.assign(rig, { host, onHands, sent: 0, hands: 0, latest: start, first: start, watching: true });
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
    if (s.midi.injected !== undefined) return s.midi.events - s.midi.injected - (this.first.midi.events - this.first.midi.injected);
    return s.midi.events - this.first.midi.events - this.sent;
  }

  async look() {
    while (this.watching) {
      const s = await status(this.host);
      if (s) {
        this.latest = s;
        const hands = this.handsIn(s);
        if (hands > 0 && !this.hands) { this.hands = hands; this.onHands(hands); }
      }
      await sleep(LOOK_EVERY_MS);
    }
  }

  send(bytes) {
    if (this.hands) throw new Error('somebody is playing: no more presses');
    this.note({ b: bytes });
    this.sent++;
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

  async startLoop(loop) {
    if (!isEmpty(await status(this.host), loop)) throw new Error('loop ' + (loop + 1) + ' is not empty');
    this.note({ loop });
    await this.press(FIRST_LOOP_PAD + loop);
  }

  async finishLoop(loop) { await this.press(FIRST_LOOP_PAD + loop); }

  async clearOwn() {
    const own = new Set(ownLoops(readJournal(this.journalPath())));
    const others = loopsInUse(await status(this.host)).filter((l) => !own.has(l));
    if (others.length) throw new Error('loops that are not ours: no clear-all');
    await this.press(0x5b);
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
  for (const off of heldNotes(entries)) sock.write(Buffer.from(off));
  await sleep(300);
  const wrong = [];
  for (const loop of ownLoops(entries)) {
    for (let k = 0; k < ATTEMPTS && !isEmpty(s = (await status(host)) || s, loop); k++) {
      if (loopFlags(s, loop) & LOOP_RECORDS) {
        await press(FIRST_LOOP_PAD + loop);
        for (let w = 0; w < 100 && loopFlags((s = (await status(host)) || s), loop) & LOOP_RECORDS; w++) await sleep(100);
        await sleep(500);
      }
      if (!isEmpty(s, loop)) await press(FIRST_LOOP_PAD + loop, ERASE_HOLD_MS);
    }
    if (!isEmpty(s = (await status(host)) || s, loop)) wrong.push('loop ' + (loop + 1) + ' is still there');
  }
  for (const [input, pad] of INPUT_PADS.entries()) {
    const touched = entries.some((e) => e.b && e.b[0] === 0x90 && e.b[1] === pad);
    for (let k = 0; touched && k < ATTEMPTS && (s = (await status(host)) || s).input_recordable[input] !== before.inputs[input]; k++) await press(pad);
    if (touched && s.input_recordable[input] !== before.inputs[input]) wrong.push('input ' + (input + 1) + ' is not as it was');
  }
  const synthTouched = entries.some((e) => e.b && e.b[0] === 0x90 && e.b[1] === SYNTH_BUTTON);
  for (let k = 0; synthTouched && k < ATTEMPTS && (s = (await status(host)) || s).synth.engaged !== before.synth; k++) {
    sock.write(Buffer.from([0x90, SHIFT, 127]));
    await sleep(150);
    await press(SYNTH_BUTTON);
    sock.write(Buffer.from([0x80, SHIFT, 0]));
    await sleep(600);
  }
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
    try { console.log(wrong.length ? 'NOT PUT BACK: ' + wrong.join('; ') : 'PUT BACK: own loops, notes, inputs and synth are as they were'); } catch {}
    process.exit(wrong.length ? 1 : 0);
  });
}

module.exports = { BorrowedRig, ask, status, sleep, isEmpty, loopsInUse, SHIFT, SYNTH_BUTTON, INPUT_PADS };
