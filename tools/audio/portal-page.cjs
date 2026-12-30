'use strict';

const FRAME_BYTES = 2048;
const FULL_FRAME = 0;
const FRAME_CHANGES = 1;
const CLOCK_ANSWER = 2;
const DIAL_PAGE_AT = 91;
const DIALS_AT = 104;
const SHELF_FAMILY_AT = 535;
const CHOSEN_SOUND_AT = 798;
const PING_EVERY_MS = 200;
const KEPT_PINGS = 150;
const DRIFT_US_PER_MS = 0.03;
const hostMs = () => performance.timeOrigin + performance.now();

class Page {
  constructor() {
    this.frame = Buffer.alloc(FRAME_BYTES);
    this.arrived = false;
    this.messages = 0;
    this.pings = [];
    this.history = [];
    this.latencyUs = { least: Infinity, most: 0 };
  }

  take(data, at = hostMs()) {
    const bytes = Buffer.from(data);
    this.messages++;
    if (bytes[0] === CLOCK_ANSWER) return this.takeClock(bytes, at);
    if (bytes[0] === FULL_FRAME) { bytes.copy(this.frame, 0, 1); this.arrived = true; }
    else if (bytes[0] === FRAME_CHANGES) {
      for (let k = 1; k < bytes.length; k += 3 + bytes[k + 2]) bytes.copy(this.frame, bytes.readUInt16LE(k), k + 3, k + 3 + bytes[k + 2]);
    } else return undefined;
    const f = this.frame;
    const seen = { at, anchorUs: Number(f.readBigInt64LE(16)), anchorBeat: f.readDoubleLE(24), bpm: f.readDoubleLE(32), phraseStart: f.readDoubleLE(40), phraseBeats: f.readFloatLE(48) };
    const last = this.history[this.history.length - 1];
    if (!last || last.anchorUs !== seen.anchorUs || last.bpm !== seen.bpm || last.phraseStart !== seen.phraseStart) this.history.push(seen);
    if (this.history.length > 20000) this.history.shift();
    const latency = f.readFloatLE(52);
    this.latencyUs = { least: Math.min(this.latencyUs.least, latency), most: Math.max(this.latencyUs.most, latency) };
    return undefined;
  }

  takeClock(bytes, at) {
    const sent = bytes.readDoubleLE(1);
    const device = Number(bytes.readBigInt64LE(9));
    this.pings.push({ at, least: device - at * 1000, most: device - sent * 1000 });
    if (this.pings.length > KEPT_PINGS) this.pings.shift();
  }

  deviceUs(at) {
    let least = -Infinity;
    let most = Infinity;
    for (const p of this.pings) {
      const drift = Math.abs(at - p.at) * DRIFT_US_PER_MS;
      least = Math.max(least, p.least - drift);
      most = Math.min(most, p.most + drift);
    }
    return at * 1000 + (least + most) / 2;
  }

  dial(index) { return this.frame.readUInt16LE(DIALS_AT + index * 2) / 65535; }
  dialPage() { return this.arrived ? this.frame[DIAL_PAGE_AT] : null; }
  shelfFamily() { return this.frame[SHELF_FAMILY_AT]; }
  chosenSound() { return this.frame[CHOSEN_SOUND_AT]; }

  phraseBeatAt(at) {
    if (!this.pings.length || !this.history.length) return null;
    let shown = this.history[0];
    for (const h of this.history) if (h.at <= at) shown = h;
    if (!(shown.phraseBeats > 0)) return null;
    const beat = shown.anchorBeat + (this.deviceUs(at) - shown.anchorUs) * shown.bpm / 60e6 - shown.phraseStart;
    return { beat: beat - Math.floor(beat / shown.phraseBeats) * shown.phraseBeats, beats: shown.phraseBeats, bpm: shown.bpm };
  }
}

function openPage(host) {
  return new Promise((resolve, reject) => {
    const page = new Page();
    const at = host + (process.env.PI_PAGE_PORT ? ':' + process.env.PI_PAGE_PORT : '');
    const socket = new WebSocket('ws://' + at + '/ws', { headers: { Origin: 'http://' + at } });
    socket.binaryType = 'arraybuffer';
    const ping = () => {
      const m = Buffer.alloc(9);
      m[0] = CLOCK_ANSWER;
      m.writeDoubleLE(hostMs(), 1);
      if (socket.readyState === 1) socket.send(m);
    };
    let pinging = null;
    page.close = () => { clearInterval(pinging); socket.close(); };
    socket.onmessage = ({ data }) => { if (typeof data !== 'string') page.take(data); };
    socket.onopen = () => {
      socket.send('{"id":1,"m":"view","p":{"visible":true}}');
      pinging = setInterval(ping, PING_EVERY_MS);
      resolve(page);
    };
    socket.onerror = () => reject(new Error('the page server refused the page'));
    socket.onclose = () => { clearInterval(pinging); page.closed = true; };
  });
}

module.exports = { Page, openPage, hostMs };
