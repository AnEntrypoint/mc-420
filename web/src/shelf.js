import { frame } from './link.js';
import { loopNote } from './catalog.js';
import { notePad } from './surface.js';
import { el, setFlag, setText } from './dom.js';
import { characterOf, familyOf, paint, signsReady } from './pictures.js';
import { loopOfPlace, shelfNow } from './places.js';

const LOOK_OF_A_NAMELESS_ONE = [0.5, 0.4, 0], PICTURE_SHARE = 0.68;
const known = { sounds: [], kits: [] };
fetch('/shelf.json').then((r) => r.json()).then((all) => {
  all.sounds.forEach((one) => { known.sounds[one.number - all.sounds[0].number] = one; });
  (all.more ?? []).forEach((one) => { known.sounds[one.place] = one; });
  all.kits.forEach((one) => { known.kits[one.number] = one; });
}).catch(() => null);
const knownOf = (isSound, at) => (isSound ? known.sounds : known.kits)[at];
const SIGNED_FAMILIES = 4;
const meanLook = (looks) => [0, 1, 2].map((k) => looks.reduce((sum, look) => sum + look[k], 0) / Math.max(1, looks.length));
const lookOfAFamily = (family, places) => meanLook(Array.from({ length: places }, (_, i) => knownOf(true, family * places + i)?.look ?? LOOK_OF_A_NAMELESS_ONE));

function shelfPad(note, column, row) {
  const picture = el('canvas.shelf-picture'), shapes = el('span.shape-dots'), node = notePad(note, ''), ink = picture.getContext('2d');
  node.classList.add('shelf-pad');
  node.style.gridArea = row + ' / ' + column;
  node.prepend(picture);
  node.append(shapes);
  let painted = '';
  return { node, note, shapes, label: node.querySelector('.pad-label'), draw(pieces, key, colour) {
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
  let sounds = [], families = [], shelves = [];
  const build = () => {
    sounds = Array.from({ length: 16 }, (_, place) => shelfPad(loopNote(loopOfPlace(place)), place % 4 + 1, Math.floor(place / 4) + 1));
    families = instrument.shelf.families.map((family, i) => shelfPad(family.note, 5, i + 1));
    shelves = instrument.shelf.shelves.map((shelf, i) => { const pad = shelfPad(shelf.note, i + 1, 5); pad.node.classList.add('shelf-door'); setText(pad.label, shelf.name); return pad; });
    root.replaceChildren(...[...sounds, ...families, ...shelves].map((p) => p.node));
  };
  const show = (pad, there, chosen) => { setFlag(pad.node, 'there', there); setFlag(pad.node, 'chosen', chosen); setFlag(pad.node, 'pressed', frame.padDown(pad.note)); };
  return { node: root, frame(hold) {
    const family = frame.shelfFamily(), isSound = hold !== null && frame.held() === instrument.shelf?.soundHold;
    const now = hold && instrument.shelf ? shelfNow(instrument.shelf, frame.held(), family, isSound ? frame.chosenPlace() : frame.chosenKit()) : null;
    root.hidden = !now;
    if (!now) return '';
    if (!sounds.length) build();
    setFlag(root, 'kits', !now.isSound);
    const shape = instrument.shelf.shapes[frame.soundShape()] ?? '', shaped = now.isSound && frame.soundShape() > 0 ? ' · ' + shape : '';
    sounds.forEach((pad, place) => {
      const there = place < now.places && frame.isOnTheShelf(place), one = knownOf(now.isSound, now.first + place), look = one?.look ?? LOOK_OF_A_NAMELESS_ONE, isChosen = there && place === now.chosenPlace;
      show(pad, there, isChosen);
      setText(pad.label, there ? one?.name ?? '' : '');
      setText(pad.shapes, isChosen && now.isSound ? instrument.shelf.shapes.map((_, i) => (i === frame.soundShape() ? '●' : '○')).join('') : '');
      pad.draw(there ? () => characterOf(look) : null, there ? look.join() : 'none', hold.colour);
    });
    families.forEach((pad, i) => {
      const look = family - now.family + i;
      show(pad, true, i === now.family);
      setText(pad.label, now.families[i]);
      pad.draw(() => (look < SIGNED_FAMILIES ? familyOf(look) : characterOf(lookOfAFamily(look, now.places))), 'family' + look + known.sounds.length, hold.colour);
    });
    shelves.forEach((pad, i) => show(pad, now.isSound, i === now.shelf));
    return now.chosenPlace < 0 ? '' : (knownOf(now.isSound, now.first + now.chosenPlace)?.name ?? '') + shaped;
  } };
}
