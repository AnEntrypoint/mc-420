const ROUND = new Uint32Array(64), START = new Uint32Array(8);
{
  let found = 0;
  for (let n = 2; found < 64; n++) {
    let prime = true;
    for (let d = 2; d * d <= n; d++) if (n % d === 0) { prime = false; break; }
    if (!prime) continue;
    if (found < 8) START[found] = (Math.sqrt(n) % 1) * 4294967296;
    ROUND[found++] = (Math.cbrt(n) % 1) * 4294967296;
  }
}

function sha256(bytes) {
  const size = (bytes.length + 72) >> 6 << 6, block = new Uint8Array(size), view = new DataView(block.buffer);
  block.set(bytes);
  block[bytes.length] = 128;
  view.setUint32(size - 4, bytes.length * 8);
  const h = Uint32Array.from(START), w = new Uint32Array(64), turn = (x, n) => x >>> n | x << 32 - n;
  for (let at = 0; at < size; at += 64) {
    for (let i = 0; i < 16; i++) w[i] = view.getUint32(at + i * 4);
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], b = w[i - 2];
      w[i] = w[i - 16] + (turn(a, 7) ^ turn(a, 18) ^ a >>> 3) + w[i - 7] + (turn(b, 17) ^ turn(b, 19) ^ b >>> 10);
    }
    let [a, b, c, d, e, f, g, k] = h;
    for (let i = 0; i < 64; i++) {
      const one = k + (turn(e, 6) ^ turn(e, 11) ^ turn(e, 25)) + (e & f ^ ~e & g) + ROUND[i] + w[i] | 0;
      const two = (turn(a, 2) ^ turn(a, 13) ^ turn(a, 22)) + (a & b ^ a & c ^ b & c) | 0;
      k = g; g = f; f = e; e = d + one | 0; d = c; c = b; b = a; a = one + two | 0;
    }
    [a, b, c, d, e, f, g, k].forEach((v, i) => { h[i] += v; });
  }
  const out = new Uint8Array(32), end = new DataView(out.buffer);
  h.forEach((v, i) => end.setUint32(i * 4, v));
  return out;
}

const utf8 = (text) => new TextEncoder().encode(text);
const hexText = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');

export function hmacHex(key, message) {
  const inner = new Uint8Array(64).fill(0x36), outer = new Uint8Array(64).fill(0x5c), k = utf8(key);
  (k.length > 64 ? sha256(k) : k).forEach((b, i) => { inner[i] ^= b; outer[i] ^= b; });
  return hexText(sha256(new Uint8Array([...outer, ...sha256(new Uint8Array([...inner, ...utf8(message)]))])));
}

export const kept = {
  get(key, fallback = null) { try { return JSON.parse(localStorage.getItem('mc420.' + key)) ?? fallback; } catch { return fallback; } },
  set(key, value) { try { localStorage.setItem('mc420.' + key, JSON.stringify(value)); } catch { return; } },
  drop(key) { try { localStorage.removeItem('mc420.' + key); } catch { return; } },
};

const listeners = new Map();
export const on = (event, run) => { if (!listeners.has(event)) listeners.set(event, new Set()); listeners.get(event).add(run); return () => listeners.get(event).delete(run); };
export const emit = (event, value) => { for (const run of listeners.get(event) ?? []) run(value); };

export const wire = { open: false, paired: false, online: false, stale: false, name: '', board: '', build: '', keeps: true, monitor: false, bytesIn: 0, bytesOut: 0 };
const binaryKinds = new Map();
export const onBinary = (kind, run) => binaryKinds.set(kind, run);

let socket = null, callId = 0, retryMs = 250;
let calls = new Map();

export function sendBytes(bytes) {
  if (socket?.readyState !== 1) return false;
  socket.send(bytes);
  wire.bytesOut += bytes.length + 6;
  return true;
}

export function call(m, p = {}) {
  return new Promise((done, fail) => {
    if (socket?.readyState !== 1) { fail(new Error('Not connected to the MC-420')); return; }
    const id = ++callId, text = JSON.stringify({ id, m, p });
    calls.set(id, { done, fail });
    socket.send(text);
    wire.bytesOut += text.length + 8;
  });
}

export const sendView = () => call('view', { visible: document.visibilityState === 'visible', monitor: wire.monitor }).catch(() => null);
export const setMonitor = (monitor) => { if (wire.monitor !== monitor) { wire.monitor = monitor; if (wire.open) sendView(); } };

async function signIn(nonce) {
  const key = kept.get('key');
  if (!key) return;
  try {
    const { stale } = await call('auth', { id: key.id, mac: hmacHex(key.token, nonce) });
    wire.paired = true;
    wire.stale = stale;
  } catch (e) {
    if (/^[0-9a-f]{32}$/.test(e.message)) kept.drop('key');
  }
}

export async function pair(name) {
  const key = await call('pair', { name });
  kept.set('key', key);
  wire.paired = true;
  emit('access');
}

const pushes = {
  async hello(m) {
    if (wire.build && m.build && wire.build !== m.build) { location.reload(); return; }
    Object.assign(wire, { open: true, name: m.name, board: m.board, build: m.build, keeps: m.keeps });
    retryMs = 250;
    emit('open');
    await Promise.all([signIn(m.nonce), sendView()]);
    emit('access');
  },
  sound(m) { wire.online = m.online; emit('sound'); },
  revoked() { wire.paired = false; kept.drop('key'); emit('access'); },
  settings(m) { wire.stale = m.stale; emit('settings'); },
};

export function connect() {
  const mine = new WebSocket('ws://' + location.host + '/ws');
  socket = mine;
  mine.binaryType = 'arraybuffer';
  mine.onmessage = ({ data }) => {
    if (typeof data !== 'string') {
      wire.bytesIn += data.byteLength + 2;
      binaryKinds.get(new Uint8Array(data)[0])?.(data);
      return;
    }
    wire.bytesIn += data.length + 2;
    const m = JSON.parse(data);
    if (m.ev) { if (pushes[m.ev]) pushes[m.ev](m); else emit(m.ev, m); return; }
    const waiting = calls.get(m.id);
    calls.delete(m.id);
    if ('e' in m) waiting?.fail(new Error(m.e)); else waiting?.done(m.r);
  };
  mine.onclose = () => {
    if (socket !== mine) return;
    Object.assign(wire, { open: false, paired: false, online: false });
    for (const { fail } of calls.values()) fail(new Error('The connection to the MC-420 dropped'));
    calls = new Map();
    emit('closed');
    setTimeout(connect, retryMs);
    retryMs = Math.min(retryMs * 1.6, 3000);
  };
}

export function wakeConnection() {
  if (wire.open) sendView();
  else if (socket?.readyState === 3) connect();
}
