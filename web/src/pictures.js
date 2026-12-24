export const MOVE_POINTS = 32, ONE = 1024;
export const INK = { held: 0, plain: 1, shade: 2, soon: 3 };
const PIECE_BYTES = 14, PLAIN = '#f4efff', SHADE = '#2a2836', GHOST = '#8c86a0';
export const OFF = '#4a4658';
export const VOLUME_KINDS = [24, 6, 28, 29, 30, 31, 32, 33];

const shape = (left, right, lowLeft, highLeft, lowRight, highRight) => ({ left, right, lowLeft, highLeft, lowRight, highRight, ink: INK.held });
const JOB_SHAPES = {
  back: [shape(60, 470, 512, 512, 170, 854), shape(470, 964, 400, 624, 400, 624)],
  radio: [shape(100, 300, 120, 340, 120, 340), shape(412, 612, 120, 600, 120, 600), shape(724, 924, 120, 900, 120, 900)],
  empty: [shape(100, 924, 100, 300, 724, 924), shape(100, 924, 724, 924, 100, 300)],
};

let drawn = null;
export const useSigns = async (bytes) => { drawn = (await WebAssembly.instantiate(bytes)).instance.exports; };
export const signsReady = () => drawn !== null;
export const kinds = () => drawn.kinds();
export const canDraw = (kind) => kind > 0 && kind < kinds();
const scaled = (v) => Math.round(v * ONE);

function piecesOf(count) {
  const all = new Int16Array(drawn.memory.buffer, drawn.pieces(), count * PIECE_BYTES / 2);
  return Array.from({ length: count }, (_, i) => { const [left, right, lowLeft, highLeft, lowRight, highRight, ink] = all.subarray(i * 7, i * 7 + 7); return { left, right, lowLeft, highLeft, lowRight, highRight, ink: ink & 255 }; });
}
const give = (values) => new Int16Array(drawn.memory.buffer, drawn.values(), values.length).set(values.map(scaled));
export const signOf = (kind, v, beat) => piecesOf(drawn.sign(kind, scaled(v), Math.floor(beat * ONE)));
export const ghostOf = (kind, v, thin) => piecesOf(drawn.ghost(kind, scaled(v), thin));
export const volumesOf = (values, bar) => { give(values); return piecesOf(drawn.volumes(Math.floor(bar * ONE))); };
export const familyOf = (at) => piecesOf(drawn.family(at));
export const characterOf = ([bright, lasts, moves]) => piecesOf(drawn.character(scaled(bright), scaled(lasts), scaled(moves)));
export const moveOf = (values, place) => { give(values); return piecesOf(drawn.move(scaled(place), 0, MOVE_POINTS)); };

const SIGN_MIDDLE = 0.6;
export const jobSign = (sign) => JOB_SHAPES[sign] ?? signOf(sign, SIGN_MIDDLE, 0);

const channels = (colour) => [1, 3, 5].map((at) => parseInt(colour.slice(at, at + 2), 16));
const mixed = (from, to, share) => { const a = channels(from), b = channels(to); return '#' + a.map((c, i) => Math.round(c + (b[i] - c) * share).toString(16).padStart(2, '0')).join(''); };
export function paint(ink, pieces, { x, y, w, h }, colour, alpha = 1) {
  const sharp = ink.getTransform().a, whole = (v) => Math.round(v * sharp) / sharp;
  const colours = [colour, PLAIN, SHADE, mixed(SHADE, colour, 18 / 32)];
  ink.globalAlpha = alpha;
  for (const p of pieces) {
    const left = whole(x + p.left * w / ONE), right = Math.max(left + 1, whole(x + p.right * w / ONE)), at = (v) => y + h - v * h / ONE;
    ink.fillStyle = colours[p.ink];
    ink.beginPath();
    ink.moveTo(left, at(p.lowLeft));
    ink.lineTo(left, at(p.highLeft));
    ink.lineTo(right, at(p.highRight));
    ink.lineTo(right, at(p.lowRight));
    ink.closePath();
    ink.fill();
  }
  ink.globalAlpha = 1;
}
export function paintWayBack(ink, now, rest, { x, y, w, h }, colour, alpha) {
  const at = (v) => x + v * (w - 10), way = now < rest ? 1 : -1, from = Math.min(at(now), at(rest)), to = Math.max(at(now), at(rest)), arrow = h * 0.32, middle = y + h / 2;
  ink.globalAlpha = alpha;
  ink.fillStyle = SHADE;
  ink.fillRect(x, middle - 1, w, 2);
  ink.strokeStyle = ink.fillStyle = GHOST;
  ink.lineWidth = 3;
  for (let tip = from + 24; tip < to - 8; tip += 24) {
    ink.beginPath();
    ink.moveTo(tip - way * arrow, middle - arrow);
    ink.lineTo(tip, middle);
    ink.lineTo(tip - way * arrow, middle + arrow);
    ink.stroke();
  }
  ink.fillRect(at(rest), y, 5, h);
  ink.fillStyle = colour;
  ink.fillRect(at(now), y, 10, h);
  ink.globalAlpha = 1;
}
export const paintGhost = (ink, kind, rest, area, alpha) => paint(ink, ghostOf(kind, rest, Math.ceil(2 * ONE / area.h)), area, GHOST, alpha);
