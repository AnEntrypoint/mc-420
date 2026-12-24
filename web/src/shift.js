import { frame } from './link.js';
import { LOOPS, SHIFT_JOBS, arrangeNote, loopNote, shiftJobAt } from './catalog.js';
import { on, wire } from './wire.js';
import { jobSign, paint, signsReady } from './pictures.js';
import { listPerformances } from './surface.js';
import { el, setFlag } from './dom.js';

const PAPER = '#f4efff', SIGN_SHARE = 0.72, COMES_BACK = 2;

const titles = new Map(), performanceAt = new Map(Array.from({ length: 10 }, (_, i) => [arrangeNote(i), i])), loopNotes = new Set(Array.from({ length: LOOPS }, (_, i) => loopNote(i)));
async function readTitles() {
  if (!wire.paired) return;
  const { performances } = await listPerformances();
  titles.clear();
  for (const p of performances) if (p.button >= 0) titles.set(p.button, p.title || p.name);
}
for (const event of ['drive', 'access']) on(event, () => readTitles().catch(() => null));

const nowOnTheInstrument = () => ({ undo: frame.flag('undo'), synth: frame.flag('synthReady'), pattern: frame.flag('pattern'), loops: Array.from({ length: LOOPS }, (_, i) => frame.loop(i)).some((l) => l.content || l.recording) });
export const shiftIsDown = () => frame.arrived && frame.flag('shift');
export const comesBack = (note) => shiftIsDown() && loopNotes.has(note) && frame.led(note) === COMES_BACK;

function wordUnderShift(note, now) {
  if (performanceAt.has(note)) return frame.led(note) ? titles.get(performanceAt.get(note)) ?? 'Saved ' + (performanceAt.get(note) + 1) : '';
  if (comesBack(note)) return 'Back';
  const job = shiftJobAt(note);
  return job?.works(now) ? job.word : '';
}
export function shiftDoor() {
  let offered = new Map(), wasDown = false;
  return {
    wordAt: (note) => offered.get(note) ?? '',
    frame() {
      const down = shiftIsDown();
      if (down && !wasDown) readTitles().catch(() => null);
      wasDown = down;
      offered = new Map();
      if (!down) return;
      const now = nowOnTheInstrument();
      for (const note of [...performanceAt.keys(), ...loopNotes, ...SHIFT_JOBS.map((job) => job.note)]) { const word = wordUnderShift(note, now); if (word) offered.set(note, word); }
    },
  };
}

export function signOnPad(node, note) {
  const sign = loopNotes.has(note) ? 'back' : shiftJobAt(note)?.sign;
  if (!sign) return { frame() {} };
  const canvas = el('canvas.shift-sign'), ink = canvas.getContext('2d');
  let painted = '';
  node.append(canvas);
  return { frame() {
    const gives = shiftIsDown() && (loopNotes.has(note) ? comesBack(note) : shiftJobAt(note).works(nowOnTheInstrument()));
    setFlag(node, 'gives', gives);
    if (!gives || !signsReady()) return;
    const w = node.clientWidth, h = node.clientHeight, sharp = Math.min(3, devicePixelRatio || 1), size = w + 'x' + h;
    if (!w || size === painted) return;
    painted = size;
    canvas.width = Math.round(w * sharp); canvas.height = Math.round(h * sharp);
    ink.setTransform(sharp, 0, 0, sharp, 0, 0);
    const side = Math.min(w, h) * SIGN_SHARE;
    paint(ink, jobSign(sign), { x: (w - side) / 2, y: (h - side) / 2, w: side, h: side }, PAPER);
  } };
}
