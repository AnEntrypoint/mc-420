export const LOOPS = 20;
export const loopNote = (i) => (i >> 2) * 8 + 2 + i % 4;
export const arrangeNote = (i) => (i >> 1) * 8 + i % 2;
export const KEYS_TAKE = { channel: 15, onTrial: 65, keep: 66 };
export const NOTE = { shift: 98, save: 93, clear: 91, stopAll: 81, live: 64, keysRecord: 65, drumRecord: 66, dub: 67, build: 68, cloud: 69, half: 70, double: 71, quant: 6, gate: 7, beat: 15, input1: 14, input2: 22, playMode: 30, patternDials: 38, tap: 88, receivers: 87 };
export const SUSTAIN = 64;
export const DIAL_CC = [48, 49, 50, 51, 54, 55, 57, 53];
export const REPEAT_NOTES = [82, 83, 84, 85, 86];
const EVERY_LOOP_PAD = 255;
export const isOnEveryLoopPad = (hold) => hold.button === EVERY_LOOP_PAD;
export function opensHold(hold, note) {
  if (isOnEveryLoopPad(hold)) return Array.from({ length: LOOPS }, (_, i) => loopNote(i)).includes(note);
  return REPEAT_NOTES.includes(hold.button) ? REPEAT_NOTES.includes(note) : hold.button === note;
}

const LFO = ['Rate', 'Depth', 'Shape', 'Target', 'Phase'];
const PATTERN = [['Rate', 'Length'], ['Gate', 'Note length'], ['Swing', 'Swing'], ['Octaves', 'Quantise'], ['Direction', 'Grid'], ['Latch', 'Record'], ['Accent', 'Accent'], ['Transpose', 'Transpose']];
export const DIAL_PAGES = [
  { name: 'Dub', dials: ['Reverb', 'Delay', 'Delay time', 'High pass', 'Resonance', 'Low pass', 'Pitch', 'Formant'] },
  { name: 'Dub, second layer', dials: ['Gate', 'Gate pattern', ...LFO.map((n) => 'LFO ' + n.toLowerCase()), 'Low-pass slope'] },
  { name: 'Build', dials: ['Reverb', 'Roll', 'Time', 'High pass', 'Resonance', 'Low pass', 'Gate', 'Pump'] },
  { name: 'Sampler envelopes', dials: ['Filter attack', 'Filter decay', 'Filter sustain', 'Filter release', 'Attack', 'Decay', 'Sustain', 'Release'] },
  { name: 'Cloud', dials: ['Reverb', 'Blend', 'Time', 'High pass', 'Resonance', 'Low pass', 'Pitch', 'Shimmer'] },
  { name: 'Synth', dials: ['Engine', 'Harmonics', 'Timbre', 'Morph', 'Cutoff', 'Resonance', 'Contour', 'Space'] },
  { name: 'Synth, second layer', dials: ['Filter model', 'Filter envelope', 'Drive', 'Motion rate', 'Motion depth', 'Aux', 'Voice', 'Octave'] },
  { name: 'Arp', dials: PATTERN.map((p) => p[0]), sequence: PATTERN.map((p) => p[1]) },
  { name: 'Build, held', dials: ['Tail', 'Rise', 'Gate rate', 'Noise', 'Tone', 'Drive', 'Gate shape', 'Pump shape'] },
  { name: 'Cloud, held', dials: ['', 'Feed', 'Density', 'Keys', 'Scatter', 'Reverse', 'Spray', 'Scale'] },
  { name: 'Big moves', dials: ['Cloud blend', 'Roll', 'Gate rate', 'Filter', 'Noise', 'Scatter', 'Shimmer', 'Gate and pump'] },
  { name: 'Dub, held', dials: ['Tail', 'Feedback', 'Mod rate', 'Tone', 'Swirl', 'Drive', 'Warble', ''] },
];
export const dialLabels = (page, hasPattern, synthDials) => (page === 7 && hasPattern ? DIAL_PAGES[7].sequence : (page === 5 || page === 6) && synthDials?.some(Boolean) ? synthDials : DIAL_PAGES[page]?.dials ?? []);
export const dialPageName = (page, hasPattern) => (page === 7 && hasPattern ? 'Sequence' : DIAL_PAGES[page]?.name ?? '');

export const dialWordAtATouch = (page, hasPattern, dialIndex, synthDials) => dialLabels(page, hasPattern, synthDials)[dialIndex] ?? '';

const always = () => true;
export const SHIFT_JOBS = [
  { note: NOTE.clear, word: 'Undo', sign: 'back', works: (now) => now.undo },
  { note: NOTE.live, word: 'Several keys', sign: 52, works: always },
  { note: NOTE.dub, word: 'Gate and LFO', sign: 19, works: always },
  { note: NOTE.build, word: 'Envelopes', sign: 38, works: always },
  { note: NOTE.cloud, word: 'Synth', sign: 34, works: (now) => now.synth },
  { note: NOTE.beat, word: 'Tap tempo', sign: 43, works: (now) => !now.loops },
  { note: NOTE.patternDials, word: 'Empty arp', sign: 'empty', works: (now) => now.pattern },
  { note: NOTE.gate, word: 'Radio', sign: 'radio', works: always },
];
export const shiftJobAt = (note) => SHIFT_JOBS.find((job) => job.note === note);

export const COLOURS = ['off', 'green', 'green', 'red', 'red', 'yellow', 'yellow'];
export const ledColour = (velocity) => COLOURS[velocity] ?? 'green';
export const ledBlinks = (velocity) => velocity === 2 || velocity === 4 || velocity === 6;

export const CONTROLS = [
  ...Array.from({ length: LOOPS }, (_, i) => ({ id: 'loop' + i, group: 'Loops', label: 'Loop ' + (i + 1), note: loopNote(i) })),
  ...Array.from({ length: 10 }, (_, i) => ({ id: 'arrange' + i, group: 'Arrangements', label: 'Arrangement ' + (i + 1), note: arrangeNote(i) })),
  { id: 'shift', group: 'Transport', label: 'Shift', note: NOTE.shift },
  { id: 'save', group: 'Transport', label: 'Save performance', word: 'Save', note: NOTE.save },
  { id: 'clear', group: 'Transport', label: 'Clear all', note: NOTE.clear },
  { id: 'stop', group: 'Transport', label: 'Stop all', note: NOTE.stopAll },
  { id: 'sustain', group: 'Transport', label: 'Sustain', cc: SUSTAIN },
  { id: 'tap', group: 'Time', label: 'Tap tempo', note: NOTE.tap },
  { id: 'receivers', group: 'Time', label: 'Start and stop the drum machine', word: 'Drum machine', note: NOTE.receivers },
  { id: 'half', group: 'Time', label: 'Half speed', note: NOTE.half },
  { id: 'double', group: 'Time', label: 'Double speed', note: NOTE.double },
  ...REPEAT_NOTES.map((note, i) => ({ id: 'repeat' + i, group: 'Time', label: 'Repeat ' + (i + 1), note })),
  { id: 'live', group: 'Sampler', label: 'Live', note: NOTE.live },
  { id: 'keysRecord', group: 'Sampler', label: 'Record keys', note: NOTE.keysRecord },
  { id: 'drumRecord', group: 'Sampler', label: 'Record drum', note: NOTE.drumRecord },
  { id: 'dub', group: 'Effects', label: 'Dub', note: NOTE.dub },
  { id: 'build', group: 'Effects', label: 'Build', note: NOTE.build },
  { id: 'cloud', group: 'Effects', label: 'Cloud', note: NOTE.cloud },
  { id: 'quant', group: 'Modes', label: 'Loop lengths', note: NOTE.quant },
  { id: 'gate', group: 'Modes', label: 'Automation', note: NOTE.gate },
  { id: 'input1', group: 'Modes', label: 'Input 1', note: NOTE.input1 },
  { id: 'input2', group: 'Modes', label: 'Input 2', note: NOTE.input2 },
  { id: 'playMode', group: 'Modes', label: 'Play mode', note: NOTE.playMode },
  { id: 'patternDials', group: 'Modes', label: 'Pattern dials', note: NOTE.patternDials },
  ...[15, 23, 31, 39].map((note, i) => ({ id: 'shuffle' + i, group: 'Modes', label: i ? 'Shuffle ' + i : 'Beat', word: i ? undefined : 'Metronome', note })),
  ...DIAL_CC.map((cc, i) => ({ id: 'dial' + i, group: 'Dials', label: 'Dial ' + (i + 1), cc })),
  { id: 'mod', group: 'Dials', label: 'Mod wheel', cc: 1 },
  { id: 'bend', group: 'Dials', label: 'Pitch', cc: 52 },
];
const PRINTED_RIGHT = { 'APC Key 25': [NOTE.shift, NOTE.stopAll], 'APC Key 25 mk2': [NOTE.shift, NOTE.stopAll] };
export function wordAtATouch(panel, note) {
  const control = CONTROLS.find((c) => c.note === note);
  return !control || control.group === 'Loops' || PRINTED_RIGHT[panel]?.includes(note) ? '' : control.word ?? control.label;
}
export const controlOf = (id) => CONTROLS.find((c) => c.id === id);
export const controlAt = (type, channel, number) => (channel === 0 ? CONTROLS.find((c) => (type === 'note' ? c.note : c.cc) === number) : null);
const NAMES = ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'];
export const noteName = (n) => NAMES[n % 12] + (Math.floor(n / 12) - 1);
export const pitchName = (n) => NAMES[n % 12];
