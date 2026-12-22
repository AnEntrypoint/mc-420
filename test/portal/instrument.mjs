import { createHmac } from 'node:crypto';

const [port, token] = process.argv.slice(2);
if (!token) { console.error('usage: node test/portal/instrument.mjs <port> <token of browser aa11>'); process.exit(2); }
let failures = 0;
const check = (name, good, detail = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good || detail === '' ? '' : ': ' + detail)); if (!good) failures++; };
const pause = (ms) => new Promise((done) => setTimeout(done, ms));

class Browser {
  bytes = Buffer.alloc(440); frames = 0; events = []; midi = 0; waiting = new Map(); next = 1;
  constructor() {
    this.socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
    this.socket.binaryType = 'arraybuffer';
    this.socket.onmessage = ({ data }) => {
      if (typeof data === 'string') {
        const m = JSON.parse(data);
        if (m.ev) { this.events.push(m); return; }
        const [done, fail] = this.waiting.get(m.id);
        if ('e' in m) fail(new Error(m.e)); else done(m.r);
        return;
      }
      const b = Buffer.from(data);
      if (b[0] === 0) b.copy(this.bytes, 0, 1);
      if (b[0] === 1) for (let at = 1; at < b.length; at += 3 + b[at + 2]) b.copy(this.bytes, b.readUInt16LE(at), at + 3, at + 3 + b[at + 2]);
      if (b[0] < 2) this.frames++;
      if (b[0] === 5) this.midi++;
    };
  }
  call(m, p = {}) { const id = this.next++; return new Promise((done, fail) => { this.waiting.set(id, [done, fail]); this.socket.send(JSON.stringify({ id, m, p })); }); }
  async event(name) { for (let i = 0; i < 200; i++) { const e = this.events.find((x) => x.ev === name); if (e) return e; await pause(50); } throw new Error('no ' + name + ' event'); }
  note(note, down) { this.socket.send(new Uint8Array([3, down ? 0x90 : 0x80, note, down ? 100 : 0])); }
  async tap(note) { this.note(note, true); await pause(60); this.note(note, false); await pause(250); }
  dial(index, value) { const raw = Math.round(value * 65535); this.socket.send(new Uint8Array([4, index, raw & 255, raw >> 8])); }
  led(note) { return this.bytes[280 + note]; }
  dialAt(index) { return this.bytes.readUInt16LE(104 + index * 2) / 65535; }
  flag(bit) { return (this.bytes.readUInt32LE(56) >>> bit & 1) === 1; }
}

try {
  const one = new Browser();
  const { nonce } = await one.event('hello');
  await one.call('auth', { id: 'aa11', mac: createHmac('sha256', token).update(nonce).digest('hex') });
  await one.call('view', { visible: true, monitor: true });
  for (let i = 0; i < 200 && !one.frames; i++) await pause(50);
  check('the real instrument answers with a frame', one.frames > 0 && one.bytes.readUInt32LE(0) === 0x3032344D);
  await pause(1500);
  const playMode = one.bytes[87], light = one.led(30);
  await one.tap(30);
  check('the play mode pad changes its mode or light', one.bytes[87] !== playMode || one.led(30) !== light, playMode + '/' + light);
  await one.tap(30);
  await one.tap(30);
  await one.tap(68);
  check('the guitar bank takes the dials', one.bytes[91] === 2, String(one.bytes[91]));
  await one.tap(67);
  check('the dub bank takes them back', one.bytes[91] === 0, String(one.bytes[91]));
  one.dial(1, 0.5);
  await pause(400);
  check('a dial lands where it was put', Math.abs(one.dialAt(1) - 0.5) < 0.02, String(one.dialAt(1)));
  one.dial(1, 0.1);
  await pause(400);
  check('and follows without a pick-up', Math.abs(one.dialAt(1) - 0.1) < 0.02, String(one.dialAt(1)));
  one.note(98, true);
  await pause(300);
  check('shift is seen as held', one.flag(5));
  one.note(98, false);
  await pause(300);
  check('and let go', !one.flag(5));
  one.note(98, true);
  await pause(200);
  one.socket.send(JSON.stringify({ id: 999, m: 'view', p: { visible: false } }));
  one.waiting.set(999, [() => null, () => null]);
  await pause(300);
  await one.call('view', { visible: true, monitor: true });
  await pause(400);
  check('a page that goes away lets go of its keys', !one.flag(5));
  check('incoming MIDI reaches the live view', one.midi > 0);
  const two = new Browser();
  await two.event('hello');
  await two.call('view', { visible: true, monitor: false });
  const pairing = two.call('pair', { name: 'Second' });
  await two.event('approve');
  await pause(500);
  check('the approve pad blinks green', one.led(7) === 2, String(one.led(7)));
  await one.tap(7);
  const paired = await Promise.race([pairing, pause(3000)]);
  check('pressing it pairs the browser', paired?.token?.length === 64);
  const status = await one.call('status');
  check('the status query parses', typeof status.xruns === 'number');
  console.log('dial page ' + one.bytes[91] + ', bluetooth radio ' + one.bytes[97] + ', timeline ' + one.flag(15) + ', bpm ' + one.bytes.readDoubleLE(32));
} catch (e) {
  check('the run finished', false, e.stack);
}
console.log(failures ? failures + ' checks failed' : 'the portal drives the real instrument');
process.exit(failures ? 1 : 0);
