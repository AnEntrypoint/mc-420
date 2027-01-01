import { onBinary, emit, wire, kept } from './wire.js';
import { clock } from './clock.js';

const SIZE = 922;
const bytes = new Uint8Array(SIZE), view = new DataView(bytes.buffer);
export const FLAG = { linkSynced: 0, usbRecording: 1, granulator: 2, synthReady: 3, synthEngaged: 4, shift: 5, latch: 6, glitch: 7, input1: 8, input2: 9, quantAll: 10, undo: 11, pattern: 12, patternStopped: 13, keysMulti: 14, timeline: 15, phrase: 16, poolLocked: 17, tooLoud: 18 };

const u8 = (at) => bytes[at], u16 = (at) => view.getUint16(at, true), u32 = (at) => view.getUint32(at, true), f64 = (at) => view.getFloat64(at, true), f32 = (at) => view.getFloat32(at, true);
const words = (from, to) => new TextDecoder().decode(bytes.subarray(from, to)).split('\0')[0];
const COMING = { gathers: 1, bar: 2, drop: 4, lengths: 8 };
export const frame = {
  arrived: false,
  flag: (name) => (u32(56) >>> FLAG[name] & 1) === 1,
  bpm: () => f64(32),
  outputLatencyMs: () => f32(52) / 1000,
  phraseBeats: () => f32(48),
  xruns: () => u32(60), skipped: () => u32(64), poolExhausted: () => u32(68),
  roundTripMs: () => u16(72) / Math.max(1, u16(74)) * 10,
  sampleRate: () => u16(74) * 100,
  core: (i) => u8(76 + i),
  inPeak: () => u8(80) / 255, outPeak: () => u8(81) / 255, masterPeak: () => u8(82) / 255,
  inputDial: (i) => u16(440 + i * 2) / 65535, inputPeak: (i) => u8(444 + i) / 255,
  poolFree: () => u8(83), linkPeers: () => u8(84), saveState: () => u8(85), savePercent: () => u8(86), playMode: () => u8(87),
  synthVoices: () => u8(92), synthLoad: () => u8(93) / 255, controllers: () => u8(94), dialPage: () => u8(91),
  bleRadio: () => u8(97), blePairing: () => u8(98), bleLinks: () => u8(99),
  bleName: () => words(408, 440),
  keyScale: () => words(446, 466), keyChord: () => words(466, 482),
  patternNotes: () => u8(100),
  surface: () => u8(102), hasController: () => u8(102) !== 0xFF, surfacePage: () => u8(103),
  padDown: (note) => (u8(482 + (note >> 3)) >> (note & 7) & 1) === 1, keyDown: (note) => (u8(498 + (note >> 3)) >> (note & 7) & 1) === 1,
  held: () => u8(514), heldDials: () => u8(515), heldDial: (i) => (u8(515) >> i & 1) === 1, dialRest: (i) => u16(516 + i * 2) / 65535,
  turnedDial: () => u8(532), handTurns: () => u8(533), holdStays: () => u8(534) === 1, isTarget: (i) => (u32(536) >>> i & 1) === 1,
  shelfFamily: () => (u8(535) === 0xFF ? -1 : u8(535)), isOnTheShelf: (place) => (u16(796) >> place & 1) === 1, chosenSound: () => u8(798), chosenKit: () => u8(799), chosenPlace: () => (u16(910) === 0xFFFF ? -1 : u16(910)), soundShape: () => u8(912),
  buildBars: () => u8(913) / 8, turnsSoon: (i) => (u32(914) >>> i & 1) === 1, loopsToTurn: () => u32(914), arrangementToCome: () => (u8(918) === 0xFF ? -1 : u8(918)), coming: (what) => (u8(919) & COMING[what]) > 0,
  sweetFrom: (i) => (u8(920) >> i & 1) === 1, sweetTo: (i) => (u8(921) >> i & 1) === 1,
  synthSound: () => words(800, 811), synthFamily: () => words(811, 822), synthDial: (i) => words(822 + i * 11, 833 + i * 11),
  heldLoop: () => { const loops = u32(536) & 0xFFFFF; return loops ? 31 - Math.clz32(loops & -loops) : -1; }, movePoint: (dialIndex, point) => u8(540 + dialIndex * 32 + point) / 255,
  dialsRepeating: () => u8(101),
  dialRepeats: (i) => (u8(101) >> i & 1) === 1,
  dial: (i) => u16(104 + i * 2) / 65535,
  led: (note) => u8(280 + note),
  loop: (i) => { const at = 120 + i * 8, state = u8(at + 2); return { level: u8(at) / 255, volume: u8(at + 1) / 255, recording: (state & 1) > 0, playing: (state & 2) > 0, content: (state & 4) > 0, beats: u16(at + 4) / 64, start: u16(at + 6) / 64 }; },
  beatAt: (deviceUs) => f64(24) + (deviceUs - Number(view.getBigInt64(16, true))) * f64(32) / 60e6,
  phraseStart: () => f64(40),
};

onBinary(0, (data) => { bytes.set(new Uint8Array(data, 1)); frame.arrived = true; wire.online = true; emit('frame'); });
onBinary(1, (data) => {
  const patch = new Uint8Array(data);
  for (let at = 1; at < patch.length;) {
    const length = patch[at + 2];
    bytes.set(patch.subarray(at + 3, at + 3 + length), patch[at] | patch[at + 1] << 8);
    at += 3 + length;
  }
  emit('frame');
});

export const METRONOME = [['red', 'off'], ['red', 'green'], ['red', 'yellow'], ['green', 'red']];
const drawers = new Set();
export const onDraw = (run) => { drawers.add(run); return () => drawers.delete(run); };
export const pace = { frameMs: 16.7, errors: [], lastBeat: null, trimMs: kept.get('screenTrimMs', 0) };
export const setTrim = (ms) => { pace.trimMs = ms; kept.set('screenTrimMs', ms); };

const gaps = [];
let previous = 0;
function draw(started) {
  requestAnimationFrame(draw);
  if (previous) {
    gaps.push(started - previous);
    if (gaps.length > 40) gaps.shift();
    pace.frameMs = [...gaps].sort((a, b) => a - b)[gaps.length >> 1];
  }
  previous = started;
  const ticking = frame.arrived && clock.ready() && frame.flag('timeline');
  const middleOfShowing = started + pace.frameMs * 1.5 + pace.trimMs;
  const beat = ticking ? frame.beatAt(clock.deviceUs(middleOfShowing)) : null;
  if (ticking) {
    const whole = Math.floor(beat);
    if (whole !== pace.lastBeat) {
      if (whole === pace.lastBeat + 1) {
        pace.errors.push((beat - whole) * 60000 / frame.bpm() - pace.frameMs / 2);
        if (pace.errors.length > 512) pace.errors.shift();
      }
      pace.lastBeat = whole;
    }
  }
  for (const run of drawers) run(beat);
}
export const startDrawing = () => requestAnimationFrame(draw);
