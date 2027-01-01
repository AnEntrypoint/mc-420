import { wire, on, kept } from './wire.js';
import { frame, METRONOME } from './link.js';
import { KEYS_TAKE, NOTE, LOOPS, REPEAT_NOTES, loopNote, arrangeNote, dialLabels, dialPageName, ledColour, ledBlinks, pitchName } from './catalog.js';
import { press, release, pressable, holdable, notePad, holdOrLatch, dial, setSustain, undoOnInstrument, toggleLatch, saveOnInstrument, loadPerformance, listPerformances, withShift, tapNote } from './surface.js';
import { el, setText, setFlag, trouble, toast } from './dom.js';
import { instrument, mirrorBlock } from './mirror.js';
import { signOnPad } from './shift.js';

const lamp = (node, velocity) => { setFlag(node, 'led', ledColour(velocity)); setFlag(node, 'blink', ledBlinks(velocity)); };
const lamps = (pads) => () => { for (const p of pads) lamp(p, frame.led(+p.dataset.note)); };
function flow(...pads) {
  const node = el('div.flow', {}, pads), sizes = new ResizeObserver(() => {
    const { width, height } = node.getBoundingClientRect(), count = pads.length;
    if (!width || !height) return;
    let best = 1, least = Infinity;
    for (let columns = 1; columns <= count; columns++) {
      const rows = Math.ceil(count / columns), shape = width / columns / (height / rows), cost = Math.abs(Math.log(shape / 1.5)) + (columns * rows - count) * 0.35 + (width / columns < 62 ? 3 : 0);
      if (cost < least) { least = cost; best = columns; }
    }
    node.style.setProperty('--columns', best);
  });
  sizes.observe(node);
  return { node, stop: () => sizes.disconnect() };
}
const beatsText = (beats) => (beats >= 4 && beats % 4 === 0 ? beats / 4 + (beats === 4 ? ' bar' : ' bars') : beats + (beats === 1 ? ' beat' : ' beats'));

function loops() {
  const cells = Array.from({ length: LOOPS }, (_, i) => {
    const bar = el('i.loop-bar'), glow = el('i.loop-glow'), size = el('span.loop-size');
    const pad = notePad(loopNote(i), String(i + 1), { ariaLabel: 'Loop ' + (i + 1) });
    pad.classList.add('loop');
    pad.prepend(glow, bar);
    pad.append(size);
    const back = signOnPad(pad, loopNote(i));
    return { pad, bar, glow, size, back, loop: null, level: -1, since: null };
  });
  const order = [4, 3, 2, 1, 0].flatMap((row) => cells.slice(row * 4, row * 4 + 4));
  return {
    node: el('div.grid.c4', {}, order.map((c) => c.pad)),
    frame() {
      cells.forEach((c, i) => {
        c.loop = frame.loop(i);
        const velocity = frame.led(loopNote(i)), state = c.loop.recording ? 'recording' : c.loop.playing && c.loop.content ? 'playing' : c.loop.content ? 'paused' : 'empty';
        setFlag(c.pad, 'state', state);
        setFlag(c.pad, 'soon', frame.turnsSoon(i) ? (c.loop.playing ? 'stops' : 'starts') : '');
        lamp(c.pad, state === 'empty' ? velocity : 0);
        if (!c.loop.recording) c.since = null;
        if (!c.loop.recording) setText(c.size, frame.turnsSoon(i) ? (c.loop.playing ? 'stops' : 'starts') : c.loop.content && c.loop.beats ? beatsText(c.loop.beats) : '');
        c.back.frame();
        const level = Math.round(c.loop.level * 20) / 20;
        if (level !== c.level) { c.level = level; c.glow.style.opacity = level; }
      });
    },
    draw(beat) {
      if (beat === null) return;
      for (const c of cells) {
        if (c.loop?.recording) {
          c.since ??= beat;
          const beats = Math.max(0, Math.floor(beat - c.since));
          setText(c.size, Math.floor(beats / 4) + 1 + '.' + (beats % 4 + 1));
        }
        if (!c.loop?.content || !c.loop.beats) { if (c.at) { c.at = 0; c.bar.style.transform = 'scaleX(0)'; } continue; }
        const at = ((beat - c.loop.start) / c.loop.beats % 1 + 1) % 1;
        c.at = at;
        c.bar.style.transform = 'scaleX(' + at.toFixed(4) + ')';
      }
    },
  };
}

const OUTSIDE_THE_SWEET = 0.15;
const sweetOf = (i) => (frame.sweetFrom(i) || frame.sweetTo(i) ? [frame.sweetFrom(i) ? OUTSIDE_THE_SWEET : 0, frame.sweetTo(i) ? 1 - OUTSIDE_THE_SWEET : 1] : [0, 0]);
const shapeWord = () => (frame.soundShape() > 0 ? ' · ' + (instrument.shelf?.shapes[frame.soundShape()] ?? '') : '');

function dials() {
  const knobs = Array.from({ length: 8 }, (_, i) => dial(i)), title = el('span.block-note');
  const bank = (note, label) => notePad(note, label);
  const banks = [bank(NOTE.dub, 'Dub'), bank(NOTE.build, 'Build'), bank(NOTE.cloud, 'Cloud')];
  const synth = el('button.pad', { type: 'button' }, el('span.pad-label', {}, 'Synth'));
  pressable(synth, { start: () => withShift(() => tapNote(NOTE.cloud)) });
  const pattern = notePad(NOTE.patternDials, 'Arp');
  const chips = el('div.chips', {}, banks, synth, pattern);
  return {
    node: el('div.dials', {}, el('div.dial-head', {}, chips, title), el('div.dial-row', {}, knobs)),
    frame() {
      const page = frame.dialPage(), sequence = frame.flag('pattern');
      const synthDials = page === 5 || page === 6 ? Array.from({ length: 8 }, (_, i) => frame.synthDial(i)) : null;
      const labels = dialLabels(page, sequence, synthDials);
      knobs.forEach((k, i) => k.update(labels[i] ?? '', ...(page === 5 && labels[i] ? sweetOf(i) : [0, 0])));
      setText(title, page === 5 || page === 6 ? frame.synthSound() + shapeWord() : page === 1 || page === 3 || page > 5 ? dialPageName(page, sequence) : '');
      banks.forEach((b, i) => { setFlag(b, 'chosen', page >> 1 === i && page < 5); });
      setFlag(synth, 'chosen', page === 5 || page === 6);
      setFlag(pattern, 'chosen', page === 7);
      setFlag(synth, 'engaged', frame.flag('synthEngaged'));
      setFlag(banks[2], 'engaged', frame.flag('granulator'));
    },
  };
}

function transport() {
  const shift = holdOrLatch('Shift', (on) => (on ? press(NOTE.shift) : release(NOTE.shift)));
  const sustain = holdOrLatch('Sustain', setSustain);
  const button = (label, run) => { const b = el('button.pad', { type: 'button' }, el('span.pad-label', {}, label)); pressable(b, { start: run }); return b; };
  const save = notePad(NOTE.save, 'Save'), undo = button('Undo', undoOnInstrument), stop = button('Stop all', () => withShift(() => tapNote(NOTE.stopAll))), clear = holdable(el('button.pad.careful', { type: 'button' }, el('span.pad-label', {}, 'Clear all'), el('span.hold-word', {}, 'Hold')), 'clear all', () => tapNote(NOTE.clear)), latch = button('Audience', toggleLatch);
  const tap = notePad(NOTE.tap, 'Tap tempo');
  save.append(el('i.progress'));
  return {
    ...flow(clear, undo, shift, sustain, tap, latch, save, stop),
    frame() {
      setFlag(shift, 'on', frame.flag('shift'));
      lamp(save, frame.led(NOTE.save));
      setFlag(undo, 'ready', frame.flag('undo'));
      setFlag(latch, 'on', frame.flag('latch'));
      setText(latch.firstChild, frame.flag('latch') ? 'Audience on' : 'Audience off');
      const saving = frame.savePercent();
      save.lastChild.style.transform = 'scaleX(' + (frame.saveState() && saving < 100 ? saving / 100 : 0) + ')';
    },
  };
}

function modes() {
  const pads = [notePad(NOTE.playMode, 'Play'), notePad(NOTE.quant, 'Loop lengths'), notePad(NOTE.input1, 'Input 1'), notePad(NOTE.input2, 'Input 2'), notePad(NOTE.gate, 'Gate'), notePad(39, 'Shuffle 3'), notePad(31, 'Shuffle 2'), notePad(23, 'Shuffle 1'), notePad(15, 'Beat')];
  const light = lamps(pads), names = ['Free play', 'Arp', 'Sequence'];
  return {
    ...flow(...pads),
    frame() {
      light();
      setText(pads[0].firstChild, names[frame.playMode()] ?? 'Play');
      setText(pads[1].firstChild, frame.flag('quantAll') ? 'Any beats' : 'Even lengths');
      setText(pads[2].firstChild, frame.flag('input1') ? 'In 1 looped' : 'In 1 through');
      setText(pads[3].firstChild, frame.flag('input2') ? 'In 2 looped' : 'In 2 through');
    },
  };
}

function time() {
  const pads = [notePad(NOTE.receivers, 'Drum machine'), notePad(NOTE.half, 'Half'), notePad(NOTE.double, 'Double'), ...REPEAT_NOTES.map((n, i) => notePad(n, 'Repeat ' + (i + 1)))];
  return { ...flow(...pads), frame: lamps(pads) };
}

function sampler() {
  const keysTake = holdable(el('button.pad', { type: 'button' }, el('span.pad-label', {}, 'Record keys'), el('span.hold-word', {}, 'Hold')), 'keep the recording', () => press(KEYS_TAKE.keep, 127, KEYS_TAKE.channel), {
    begin: () => press(KEYS_TAKE.onTrial, 127, KEYS_TAKE.channel),
    end: () => { release(KEYS_TAKE.keep, KEYS_TAKE.channel); release(KEYS_TAKE.onTrial, KEYS_TAKE.channel); },
  });
  keysTake.dataset.note = NOTE.keysRecord;
  const pads = [notePad(NOTE.live, 'Live'), keysTake, notePad(NOTE.drumRecord, 'Record drum')];
  return { ...flow(...pads), frame: lamps(pads) };
}

function arrangements() {
  const pads = Array.from({ length: 10 }, (_, i) => notePad(arrangeNote(i), i % 2 ? ['EDM', 'Psytrance', 'Lo-fi', 'Boom bap', 'Percussive'][4 - (i >> 1)] : String.fromCharCode(65 + 4 - (i >> 1)), { ariaLabel: 'Arrangement ' + (i + 1) }));
  const order = [4, 3, 2, 1, 0].flatMap((row) => pads.slice(row * 2, row * 2 + 2));
  return { node: el('div.grid.c2', {}, order), frame: lamps(pads) };
}

function saved() {
  const list = el('div.saved');
  const refresh = async () => {
    if (!wire.paired) { list.replaceChildren(el('p.hint', {}, 'Pair this browser to see saved performances.')); return; }
    const { mounted, performances } = await listPerformances();
    const rows = performances.filter((p) => p.button >= 0).sort((a, b) => b.order - a.order);
    list.replaceChildren(...(rows.length ? rows.map((p) => {
      const row = el('button.pad.wide', { type: 'button' }, el('span.pad-label', {}, p.title || p.name), el('span.loop-size', {}, p.bpm.toFixed(1) + ' BPM'));
      return holdable(row, 'load ' + (p.title || p.name), () => { toast('Loading ' + (p.title || p.name)); loadPerformance(p.button).catch(trouble); });
    }) : [el('p.hint', {}, mounted ? 'Nothing saved yet. Save keeps the whole performance on the USB drive.' : 'Plug in a USB drive to save performances.')]));
  };
  const later = () => refresh().catch(() => null);
  later();
  const stops = [on('drive', later), on('access', later)];
  let saving = 0;
  return { node: list, frame() { const now = frame.saveState(); if (saving !== now) later(); saving = now; }, stop: () => stops.forEach((s) => s()) };
}

const BLACK = new Set([1, 3, 6, 8, 10]);
const velocityAt = (node, e) => { const box = node.getBoundingClientRect(); return e.pointerId === 'key' ? 100 : Math.round(40 + 87 * Math.max(0, Math.min(1, (e.clientY - box.top) / box.height))); };

const scaleWords = (name) => { const [root, ...scale] = name.split(' '); return 'Scale ' + root + ' ' + scale.join(' ').toLowerCase(); };
const harmonyWords = () => [frame.keyScale() && scaleWords(frame.keyScale()), frame.keyChord() && 'Chord ' + frame.keyChord().toLowerCase()].filter(Boolean).join(' · ');

function keys() {
  let octave = kept.get('octave', 4);
  const board = el('div.keyboard'), name = el('span.block-note'), harmony = el('span.block-note');
  const playing = new Map();
  const keyUnder = (e) => document.elementFromPoint(e.clientX, e.clientY)?.closest('[data-key]');
  const sound = (id, node, e) => {
    const was = playing.get(id), note = node && board.contains(node) ? +node.dataset.key : null;
    if (was === note) return;
    if (was !== null && was !== undefined) { release(was, 1); board.querySelector('[data-key="' + was + '"]')?.classList.remove('down'); }
    playing.set(id, note);
    if (note !== null) { press(note, velocityAt(node, e), 1); node.classList.add('down'); }
  };
  pressable(board, { start: (e) => sound(e.pointerId, keyUnder(e), e), move: (e) => sound(e.pointerId, keyUnder(e), e), end: (e) => { sound(e.pointerId, null, e); playing.delete(e.pointerId); } });
  const draw = () => {
    const whites = board.clientWidth > 900 ? 22 : board.clientWidth > 560 ? 15 : 8, first = octave * 12, made = [];
    let white = 0;
    for (let n = first; white < whites && n < 128; n++) {
      const black = BLACK.has(n % 12), wide = 100 / whites;
      made.push(el(black ? 'i.key.black' : 'i.key', { 'data-key': n, style: { left: (black ? white * wide - wide * 0.31 : white * wide) + '%', width: (black ? wide * 0.62 : wide) + '%' } }, n % 12 === 0 ? pitchName(n) + (n / 12 - 1) : ''));
      if (!black) white++;
    }
    board.replaceChildren(...made);
    setText(name, 'From C' + (octave - 1));
  };
  const shiftOctave = (by) => { octave = Math.max(0, Math.min(8, octave + by)); kept.set('octave', octave); draw(); };
  const sizes = new ResizeObserver(draw);
  sizes.observe(board);
  return {
    node: el('div.keys', {}, el('div.dial-head', {}, el('div.chips', {}, el('button.pad', { type: 'button', onclick: () => shiftOctave(-1) }, 'Octave down'), el('button.pad', { type: 'button', onclick: () => shiftOctave(1) }, 'Octave up')), name, harmony), board),
    frame() { setText(harmony, harmonyWords()); },
    stop: () => sizes.disconnect(),
  };
}

function drums() {
  const pads = Array.from({ length: 25 }, (_, i) => {
    const pad = el('button.pad', { type: 'button', ariaLabel: 'Drum ' + (i + 1) }, el('span.pad-label', {}, String(i + 1)));
    pressable(pad, { start: (e) => press(48 + i, velocityAt(pad, e), 1), end: () => release(48 + i, 1) });
    return pad;
  });
  return { node: el('div.grid.c5', {}, [4, 3, 2, 1, 0].flatMap((row) => pads.slice(row * 5, row * 5 + 5))) };
}

export function beatRow() {
  const cells = Array.from({ length: 16 }, () => el('i'));
  let lit = -1;
  return {
    node: el('div.beats', { ariaHidden: 'true' }, cells),
    draw(beat) {
      const at = beat === null ? -1 : (Math.floor(beat) % 16 + 16) % 16;
      if (at !== lit) {
        if (lit >= 0) { cells[lit].className = ''; cells[lit].style.opacity = ''; }
        lit = at;
        if (at >= 0) cells[at].className = METRONOME[at >> 2][0] === 'green' ? 'on green' : at % 4 ? 'on' : 'on top';
      }
      if (at >= 0) cells[at].style.opacity = (1 - 0.55 * (beat - Math.floor(beat))).toFixed(2);
    },
  };
}

function beat() {
  const row = beatRow(), count = el('div.count'), tempo = el('div.tempo'), phrase = el('i.phrase-bar');
  return {
    node: el('div.beat', {}, row.node, el('div.beat-numbers', {}, count, tempo), el('div.phrase', {}, phrase)),
    frame() { setText(tempo, frame.flag('timeline') ? frame.bpm().toFixed(1) + ' BPM' : 'No tempo yet'); },
    draw(now) {
      row.draw(now);
      if (now === null) { setText(count, '–'); return; }
      const whole = Math.floor(now);
      setText(count, ((whole >> 2) % 4 + 4) % 4 + 1 + '.' + ((whole % 4 + 4) % 4 + 1));
      const length = frame.flag('phrase') ? frame.phraseBeats() : 16;
      phrase.style.transform = 'scaleX(' + ((((now - frame.phraseStart()) / length) % 1 + 1) % 1).toFixed(4) + ')';
    },
  };
}

function grid() {
  const pads = Array.from({ length: 40 }, (_, i) => { const note = (4 - (i >> 3)) * 8 + i % 8; return notePad(note, ''); });
  return { node: el('div.grid.c8', {}, pads), frame: lamps(pads) };
}

export const BLOCKS = {
  loops: { title: 'Loops', build: loops },
  dials: { title: 'Dials', build: dials },
  transport: { title: 'Transport', build: transport },
  arrangements: { title: 'Arrangements', build: arrangements },
  saved: { title: 'Saved performances', build: saved },
  modes: { title: 'Modes', build: modes },
  time: { title: 'Time and repeat', build: time },
  sampler: { title: 'Sampler', build: sampler },
  keys: { title: 'Keys', build: keys },
  drums: { title: 'Drums', build: drums },
  beat: { title: 'Beat', build: beat },
  grid: { title: 'Controller grid', build: grid },
  mirror: { title: 'Instrument', build: mirrorBlock },
};
