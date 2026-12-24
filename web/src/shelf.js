import { frame } from './link.js';
import { loopNote } from './catalog.js';
import { notePad } from './surface.js';
import { el, setFlag, setText } from './dom.js';
import { characterOf, familyOf, paint, signsReady } from './pictures.js';
import { loopOfPlace, shelfNow } from './places.js';

const LOOK_OF_A_NAMELESS_ONE = [0.5, 0.4, 0], PICTURE_SHARE = 0.74;
const known = { sounds: [], kits: [] };
fetch('/shelf.json').then((r) => r.json()).then((all) => Object.assign(known, all)).catch(() => null);
const knownOf = (isSound, number) => (isSound ? known.sounds : known.kits).find((one) => one.number === number);

function shelfPad(note, column, row) {
  const picture = el('canvas.shelf-picture'), node = notePad(note, ''), ink = picture.getContext('2d');
  node.classList.add('shelf-pad');
  node.style.gridArea = row + ' / ' + column;
  node.prepend(picture);
  let painted = '';
  return { node, note, label: node.querySelector('.pad-label'), draw(pieces, key, colour) {
    const sharp = Math.min(2, devicePixelRatio || 1), w = node.clientWidth, h = node.clientHeight * PICTURE_SHARE, state = [key, colour, w, h].join();
    if (!w || !signsReady() || state === painted) return;
    painted = state;
    picture.width = Math.round(w * sharp); picture.height = Math.round(h * sharp);
    ink.setTransform(sharp, 0, 0, sharp, 0, 0);
    if (pieces) paint(ink, pieces(), { x: w * 0.12, y: h * 0.12, w: w * 0.76, h: h * 0.8 }, colour);
  } };
}

export function soundsInHand(instrument) {
  const root = el('div.hold-shelf', { hidden: true });
  let sounds = [], families = [];
  const build = () => {
    sounds = Array.from({ length: 16 }, (_, place) => shelfPad(loopNote(loopOfPlace(place)), place % 4 + 1, Math.floor(place / 4) + 1));
    families = instrument.shelf.families.map((family, i) => { const pad = shelfPad(family.note, 5, i + 1); setText(pad.label, family.name); return pad; });
    root.replaceChildren(...sounds.map((p) => p.node), ...families.map((p) => p.node));
  };
  return { node: root, frame(hold) {
    const family = frame.shelfFamily(), isSound = hold !== null && frame.held() === instrument.shelf?.soundHold;
    const now = hold && instrument.shelf ? shelfNow(instrument.shelf, frame.held(), family, isSound ? frame.chosenSound() : frame.chosenKit()) : null;
    root.hidden = !now;
    if (!now) return '';
    if (!sounds.length) build();
    sounds.forEach((pad, place) => {
      const there = place < now.places && frame.isOnTheShelf(place), look = knownOf(now.isSound, now.first + place)?.look ?? LOOK_OF_A_NAMELESS_ONE;
      setFlag(pad.node, 'there', there);
      setFlag(pad.node, 'chosen', there && place === now.chosenPlace);
      setFlag(pad.node, 'pressed', frame.padDown(pad.note));
      pad.draw(there ? () => characterOf(look) : null, there ? look.join() : 'none', hold.colour);
    });
    families.forEach((pad, i) => {
      setFlag(pad.node, 'there', true);
      setFlag(pad.node, 'chosen', i === family);
      setFlag(pad.node, 'pressed', frame.padDown(pad.note));
      pad.draw(() => familyOf(i), 'family' + i, hold.colour);
    });
    return now.chosenPlace < 0 ? '' : knownOf(now.isSound, now.first + now.chosenPlace)?.name ?? '';
  } };
}
