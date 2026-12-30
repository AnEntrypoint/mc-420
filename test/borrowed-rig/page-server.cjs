'use strict';
const crypto = require('crypto');
const http = require('http');

const WEBSOCKET_NAME = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11';
const FRAME_BYTES = 921;
const CLOCK_ANSWER = 2;

const DIAL_CCS = [48, 49, 50, 51, 54, 55, 57, 53];
const SYNTH_PAGE = 5;
const STATION_PADS = { 67: 0, 68: 2, 69: 4 };
const HELD_PAGES = { 68: 8, 69: 9 };
const LIVE_BUTTON = 64;
const SHELF_FAMILY_PADS = [39, 31, 23, 15];
const atStart = () => ({
  0: [0, 0, 0.5, 0, 0, 1, 0, 0.504], 1: [0, 0, 0.3, 0, 0, 0, 0, 0], 2: [0, 0, 0.357, 0, 0, 0, 0, 0], 4: [0, 0, 0.65, 0, 0, 0, 0.5, 0],
  5: [0.03, 0.5, 0.5, 0.5, 0.7, 0.2, 0.45, 0.3], 8: [0.4, 0, 0.5, 0, 0.5, 0, 0.5, 0.5], 9: [0, 0, 0.5, 0, 0.3, 0, 0.1, 0],
});

class FakeDials {
  constructor() { Object.assign(this, { value: atStart(), raw: Array(8).fill(-1), stuck: false, knobsOnSynth: false, station: 0, held: null, used: false, dropped: 0, most: atStart(), sound: 25, shelf: false, family: 0, mute: false }); }

  shelfPad(note, down) {
    if (note === LIVE_BUTTON) { this.shelf = down; return true; }
    if (!this.shelf) return false;
    if (!down) return true;
    const family = SHELF_FAMILY_PADS.indexOf(note);
    const [row, column] = [Math.floor(note / 8), note % 8 - 2];
    if (family >= 0) this.family = family;
    else if (!this.mute && row >= 1 && row <= 4 && column >= 0 && column < 4) {
      const sound = 25 + this.family * 16 + (4 - row) * 4 + column;
      if (sound !== this.sound && !this.stuck) this.value[SYNTH_PAGE] = atStart()[SYNTH_PAGE];
      this.sound = sound;
    }
    return true;
  }

  connected() { this.raw = Array(8).fill(-1); }
  page() { return this.held !== null ? this.held : this.knobsOnSynth ? SYNTH_PAGE : this.station; }

  placeOf(dial) {
    const page = this.page();
    const shared = (page === 2 || page === 4) && dial >= 3 && dial <= 5 || page === 4 && dial === 0;
    return this.value[shared ? 0 : page];
  }

  shown() { return Array.from({ length: 8 }, (_, dial) => this.placeOf(dial)[dial]); }

  synthGesture(engaged) {
    const goesOff = engaged && this.knobsOnSynth;
    this.knobsOnSynth = !goesOff;
    return !goesOff;
  }

  pad(note, down, shift) {
    if (!(note in STATION_PADS) || (shift && note === 69)) return;
    if (down) {
      if (note === 67) { this.station = shift ? 1 : 0; this.knobsOnSynth = false; }
      else if (shift) { this.station = 3; this.knobsOnSynth = false; }
      else { this.held = HELD_PAGES[note]; this.used = false; }
    } else if (this.held === HELD_PAGES[note] && this.held !== undefined) {
      this.held = null;
      if (this.used) return;
      if (this.page() === STATION_PADS[note]) this.dropped++;
      this.station = STATION_PADS[note];
      this.knobsOnSynth = false;
    }
  }

  turn(cc, data) {
    const dial = DIAL_CCS.indexOf(cc);
    if (dial < 0 || this.stuck) return;
    const place = this.placeOf(dial);
    const [held, last, now] = [place[dial], this.raw[dial] / 127, data / 127];
    if (this.raw[dial] < 0) place[dial] = now;
    else if (now > last) place[dial] = held + (now - last) * (1 - held) / Math.max(1 - last, 1e-3);
    else if (now < last) place[dial] = held - (last - now) * held / Math.max(last, 1e-3);
    this.raw[dial] = data;
    this.used = true;
    for (const page of Object.keys(this.value)) this.most[page] = this.most[page].map((v, k) => Math.max(v, this.value[page][k]));
  }

  like(contour, space) { return Math.abs(this.value[5][6] - contour) < 0.005 && Math.abs(this.value[5][7] - space) < 0.005; }
  untouched() { return this.station === 0 && this.held === null && !this.dropped && Object.entries(atStart()).every(([page, was]) => was.every((v, k) => Math.abs(v - this.value[page][k]) < 0.005)); }
}

function wsBinary(data) {
  const head = data.length < 126 ? Buffer.from([0x82, data.length]) : Buffer.from([0x82, 126, data.length >> 8, data.length & 255]);
  return Buffer.concat([head, data]);
}

function clientMessages(bytes) {
  const messages = [];
  let at = 0;
  while (at + 6 <= bytes.length) {
    const length = bytes[at + 1] & 127;
    const body = at + (length === 126 ? 4 : 2);
    const size = length === 126 ? bytes.readUInt16BE(at + 2) : length;
    if (body + 4 + size > bytes.length) break;
    const mask = bytes.subarray(body, body + 4);
    messages.push(Buffer.from(bytes.subarray(body + 4, body + 4 + size).map((b, k) => b ^ mask[k % 4])));
    at = body + 4 + size;
  }
  return { messages, rest: bytes.subarray(at) };
}

async function servePage(host, { dials, fill = () => {}, deviceUs = () => 0, pages = new Set() }) {
  const server = http.createServer();
  server.on('upgrade', (request, socket) => {
    const accept = crypto.createHash('sha1').update(request.headers['sec-websocket-key'] + WEBSOCKET_NAME).digest('base64');
    socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + accept + '\r\n\r\n');
    const show = () => {
      const frame = Buffer.alloc(1 + FRAME_BYTES);
      const now = dials();
      frame[1 + 91] = now.page();
      now.shown().forEach((v, k) => frame.writeUInt16LE(Math.round(v * 65535), 1 + 104 + 2 * k));
      frame[1 + 535] = now.shelf ? now.family : 0xff;
      frame[1 + 798] = now.sound;
      fill(frame.subarray(1));
      socket.write(wsBinary(frame));
    };
    let showing = null;
    let rest = Buffer.alloc(0);
    pages.add(socket);
    socket.on('error', () => {});
    socket.on('close', () => { clearInterval(showing); pages.delete(socket); });
    socket.on('data', (data) => {
      const read = clientMessages(Buffer.concat([rest, data]));
      rest = read.rest;
      for (const m of read.messages) {
        if (m.includes('"visible":true')) showing = showing || setInterval(show, 50);
        if (m[0] !== CLOCK_ANSWER || m.length !== 9) continue;
        const pong = Buffer.alloc(17);
        m.copy(pong);
        pong.writeBigInt64LE(BigInt(deviceUs()), 9);
        socket.write(wsBinary(pong));
      }
    });
  });
  await new Promise((r) => server.listen(0, host, r));
  return { port: server.address().port, pages, close: () => { for (const s of pages) s.destroy(); server.close(); } };
}

module.exports = { servePage, FakeDials };
