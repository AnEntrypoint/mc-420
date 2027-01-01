import { sendBytes, wire, on, call } from './wire.js';
import { frame, onDraw } from './link.js';
import { NOTE, SUSTAIN } from './catalog.js';
import { el, setText, toast, dropHint } from './dom.js';

const TAP_MS = 260, HOLD_MS = 500;
const down = new Map();
export const touch = { echoes: [], pending: null, dialSentAt: -Infinity };

export const pressedHere = (note) => down.has(keyOf(0, note));
export const midi = (...bytes) => sendBytes(new Uint8Array([3, ...bytes]));
const keyOf = (channel, note) => channel << 7 | note;

export function press(note, velocity = 110, channel = 0) {
  const key = keyOf(channel, note), held = down.get(key) ?? 0;
  down.set(key, held + 1);
  if (held) return;
  if (channel === 0) touch.pending = { note, before: frame.led(note), at: performance.now() };
  midi(0x90 | channel, note, velocity);
}
export function release(note, channel = 0) {
  const key = keyOf(channel, note), held = down.get(key) ?? 0;
  if (!held) return;
  if (held > 1) { down.set(key, held - 1); return; }
  down.delete(key);
  midi(0x80 | channel, note, 0);
}
export function releaseAll() {
  for (const key of [...down.keys()]) { down.set(key, 1); release(key & 127, key >> 7); }
  setSustain(false);
  for (const button of latches) button.reset();
  for (const cancel of [...holding]) cancel();
}
on('frame', () => {
  const p = touch.pending;
  if (!p || frame.led(p.note) === p.before) return;
  touch.pending = null;
  const took = performance.now() - p.at;
  if (took < 1000) touch.echoes.push(took);
  if (touch.echoes.length > 100) touch.echoes.shift();
});

const pause = (ms) => new Promise((done) => setTimeout(done, ms));
export async function tapNote(note) { press(note); await pause(30); release(note); }
export async function withShift(run) {
  press(NOTE.shift);
  await pause(40);
  try { await run(); } finally { await pause(30); release(NOTE.shift); }
}
export const undoOnInstrument = () => withShift(() => tapNote(NOTE.clear));
export const toggleLatch = () => withShift(async () => { midi(0xB0, SUSTAIN, 127); await pause(30); midi(0xB0, SUSTAIN, 0); });
export const loadPerformance = (button) => withShift(async () => {
  await pause(150);
  await tapNote((button >> 1) * 8 + button % 2);
  await pause(120);
  await tapNote((button >> 1) * 8 + button % 2);
});

let sustained = false;
export function setSustain(on) { if (sustained !== on) { sustained = on; midi(0xB0, SUSTAIN, on ? 127 : 0); } }
export const isSustained = () => sustained;

export function sendDial(index, value) {
  touch.dialSentAt = performance.now();
  const raw = Math.round(Math.max(0, Math.min(1, value)) * 65535);
  sendBytes(new Uint8Array([4, index, raw & 255, raw >> 8]));
}

export const FIRST_INPUT_DIAL = 8;

const refuses = () => { if (!wire.paired) { document.dispatchEvent(new CustomEvent('needpair')); return true; } return false; };

export function pressable(node, { start, end, move = null, whileEditing = false }) {
  const active = new Set();
  const finish = (e) => { if (active.delete(e.pointerId)) { if (!active.size) node.classList.remove('down'); end?.(e); } };
  node.addEventListener('pointerdown', (e) => {
    if (e.button || (!whileEditing && document.body.classList.contains('editing'))) return;
    e.preventDefault();
    if (refuses()) return;
    node.setPointerCapture(e.pointerId);
    active.add(e.pointerId);
    node.classList.add('down');
    start(e);
  });
  if (move) node.addEventListener('pointermove', (e) => { if (active.has(e.pointerId)) move(e); });
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) node.addEventListener(type, finish);
  node.addEventListener('contextmenu', (e) => e.preventDefault());
  node.addEventListener('keydown', (e) => {
    if (e.repeat || (e.key !== 'Enter' && e.key !== ' ')) return;
    e.preventDefault();
    if (refuses()) return;
    active.add('key');
    node.classList.add('down');
    start({ clientX: 0, clientY: 0, pointerId: 'key' });
  });
  node.addEventListener('keyup', (e) => { if (e.key === 'Enter' || e.key === ' ') finish({ pointerId: 'key' }); });
  node.addEventListener('blur', () => finish({ pointerId: 'key' }));
  return node;
}

const holding = new Set();
export function holdable(node, purpose, run, { begin = null, end = null, whileEditing = false } = {}) {
  let timer = 0, begun = false;
  const stopFilling = () => { clearTimeout(timer); timer = 0; holding.delete(cancel); node.classList.remove('filling'); };
  const finish = () => { if (begun) { begun = false; end?.(); } };
  const cancel = () => { stopFilling(); finish(); };
  node.classList.add('hold');
  node.style.setProperty('--hold', HOLD_MS + 'ms');
  node.setAttribute('aria-description', 'Hold for half a second');
  node.prepend(el('i.hold-fill'));
  return pressable(node, {
    whileEditing,
    start() {
      begun = true;
      dropHint();
      holding.add(cancel);
      node.classList.add('filling');
      begin?.();
      timer = setTimeout(() => { stopFilling(); run(); }, HOLD_MS);
    },
    move(e) {
      if (!timer) return;
      const box = node.getBoundingClientRect();
      if (e.clientX < box.left || e.clientX > box.right || e.clientY < box.top || e.clientY > box.bottom) cancel();
    },
    end(e) {
      if (timer && (e.type === 'pointerup' || e.pointerId === 'key')) toast('Keep holding to ' + purpose);
      cancel();
    },
  });
}

export function notePad(note, label, more = {}) {
  const pad = el('button.pad', { type: 'button', ...more }, el('span.pad-label', {}, label));
  pressable(pad, { start: () => press(note), end: () => release(note) });
  pad.dataset.note = note;
  return pad;
}

const latches = new Set();
export function holdOrLatch(label, turn) {
  let latched = false, wasLatched = false, at = 0;
  const node = el('button.pad.latch', { type: 'button', ariaPressed: 'false' }, el('span.pad-label', {}, label));
  const show = () => { node.setAttribute('aria-pressed', String(latched)); };
  pressable(node, {
    start() { wasLatched = latched; at = performance.now(); if (!latched) turn(true); },
    end() {
      const tapped = performance.now() - at < TAP_MS;
      latched = tapped && !wasLatched;
      if (!latched) turn(false);
      show();
    },
  });
  node.reset = () => { latched = false; show(); };
  latches.add(node);
  return node;
}

export function dial(index) {
  const ring = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  ring.setAttribute('viewBox', '0 0 100 100');
  ring.innerHTML = '<circle class="track" cx="50" cy="50" r="41" pathLength="100" stroke-dasharray="75 100"/><circle class="sweet" cx="50" cy="50" r="41" pathLength="100" stroke-dasharray="0 100"/><circle class="value" cx="50" cy="50" r="41" pathLength="100" stroke-dasharray="0 100"/>';
  const arc = ring.lastChild, good = ring.querySelector('.sweet'), name = el('span.dial-name'), amount = el('span.dial-amount');
  const node = el('div.dial', { tabIndex: 0, role: 'slider', 'aria-valuemin': 0, 'aria-valuemax': 100 }, el('div.dial-face', {}, ring, amount), name);
  let value = 0, shown = -1, mineUntil = 0, from = null;
  const show = () => {
    const percent = Math.round(value * 100);
    if (Math.abs(value - shown) < 0.002) return;
    shown = value;
    arc.setAttribute('stroke-dasharray', value * 75 + ' 100');
    setText(amount, String(percent));
    node.setAttribute('aria-valuenow', percent);
  };
  const turnTo = (v) => { value = Math.max(0, Math.min(1, v)); mineUntil = performance.now() + 350; sendDial(index, value); show(); };
  pressable(node, {
    start(e) { from = { y: e.clientY, x: e.clientX, value }; },
    move(e) {
      for (const p of e.getCoalescedEvents?.().slice(-1) ?? [e]) turnTo(from.value + (from.y - p.clientY + (p.clientX - from.x) * 0.5) / (e.shiftKey ? 900 : 220));
    },
    end() { from = null; },
  });
  node.addEventListener('wheel', (e) => { e.preventDefault(); if (!refuses()) turnTo(value - Math.sign(e.deltaY) * (e.shiftKey ? 0.005 : 0.02)); }, { passive: false });
  node.addEventListener('keydown', (e) => {
    const step = { ArrowUp: 0.01, ArrowRight: 0.01, ArrowDown: -0.01, ArrowLeft: -0.01, PageUp: 0.1, PageDown: -0.1 }[e.key];
    if (step && !refuses()) { e.preventDefault(); turnTo(value + step); }
  });
  let sweet = '';
  node.update = (label, from01 = 0, to01 = 0) => {
    const range = (to01 - from01) * 75 + ' 100';
    if (range + from01 !== sweet) { sweet = range + from01; good.setAttribute('stroke-dasharray', range); good.setAttribute('stroke-dashoffset', -from01 * 75); }
    setText(name, label || 'Unused');
    node.classList.toggle('unused', !label);
    node.setAttribute('aria-label', label || 'Unused dial');
    if (from || performance.now() < mineUntil) return;
    value = frame.dial(index);
    show();
  };
  return node;
}

export function setInputLevel(input, value) {
  if (refuses()) return false;
  sendDial(FIRST_INPUT_DIAL + input, value);
  return true;
}

export const eachDraw = onDraw;
document.addEventListener('visibilitychange', () => { if (document.visibilityState !== 'visible') releaseAll(); });
addEventListener('blur', releaseAll);
on('closed', () => { down.clear(); sustained = false; touch.pending = null; for (const button of latches) button.reset(); for (const cancel of [...holding]) cancel(); });
export const saveOnInstrument = () => tapNote(NOTE.save);
export const listPerformances = () => call('drive.list');
