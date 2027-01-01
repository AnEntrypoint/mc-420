import { readFileSync } from 'node:fs';
import { VOLUME_KINDS, canDraw, characterOf, familyOf, ghostOf, jobSign, kinds, moveOf, signOf, useSigns } from '../../web/src/pictures.js';
import { DIAL_PAGES, LOOPS, REPEAT_NOTES, SHIFT_JOBS, dialLabels, dialWordAtATouch, loopNote, opensHold, wordAtATouch } from '../../web/src/catalog.js';
import { counterShown, selfTestShown } from '../../web/src/selftest.js';
import { DIAL_COUNT, dialPlaces, stageRooms, heightsAtRest, heightsAtTheDoor, loopOfPlace, shelfNow, tileAt, roomFor } from '../../web/src/places.js';

const CELLS = 120, LEAST_APART = 0.07, STEP = 0.05;
const { holds, panels, shelf } = JSON.parse(readFileSync(new URL('../../web/panels.json', import.meta.url), 'utf8'));
let failures = 0;
const check = (name, wrong) => { console.log((wrong.length ? 'FAIL ' : 'ok   ') + name + (wrong.length ? ': ' + wrong.slice(0, 6).join('; ') : '')); if (wrong.length) failures++; };

await useSigns(readFileSync(new URL('../../web/signs/signs.wasm', import.meta.url)));
function seen(pieces) {
  const cells = new Uint8Array(CELLS * CELLS);
  for (const p of pieces) for (let cx = 0; cx < CELLS; cx++) {
    const x = (cx + 0.5) / CELLS * 1024;
    if (x < p.left || x >= p.right) continue;
    const along = (x - p.left) / (p.right - p.left), low = p.lowLeft + (p.lowRight - p.lowLeft) * along, high = p.highLeft + (p.highRight - p.highLeft) * along;
    for (let cy = 0; cy < CELLS; cy++) { const y = (cy + 0.5) / CELLS * 1024; if (y >= low && y < high) cells[cy * CELLS + cx] = p.ink + 1; }
  }
  return cells;
}
const apart = (a, b) => a.reduce((other, ink, i) => other + (ink !== b[i]), 0) / a.length;
const values = Array.from({ length: 1 / STEP + 1 }, (_, i) => i * STEP), IN_PLACES = [10, 13, 33, 35, 41, 42, 52, 53, 54, 55], NO_DIAL_FROM = 56, SOUNDS_THE_SAME = (kind, from, to) => kind === 32 && from > 0.449 && to < 0.551;
const pictures = Array.from({ length: kinds() - 1 }, (_, i) => ({ kind: i + 1, points: values.map((v) => JSON.stringify(signOf(i + 1, v, 0))), at: values.map((v) => seen(signOf(i + 1, v, 0))) }));

check('every step of every control changes its picture', pictures.filter((p) => p.kind < NO_DIAL_FROM && !IN_PLACES.includes(p.kind)).flatMap((p) => values.slice(2).filter((v, i) => p.points[i] === p.points[i + 2] && !SOUNDS_THE_SAME(p.kind, values[i], v)).map((v) => 'picture ' + p.kind + ' at ' + v.toFixed(2))));
check('two different controls never look alike', pictures.flatMap((a, i) => pictures.slice(i + 1).flatMap((b) => a.at.flatMap((x, n) => (values[n] > 0.15 && apart(x, b.at[n]) < LEAST_APART ? ['pictures ' + a.kind + ' and ' + b.kind + ' at ' + values[n].toFixed(2)] : [])))));
check('every picture the table names can be drawn', holds.flatMap((h) => h.dials.filter((d) => d.picture && !canDraw(d.picture)).map((d) => h.name + ' ' + d.name)));
check('no picture stands twice in a hold', holds.flatMap((h) => { const drawn = h.dials.map((d) => d.picture).filter(Boolean); return new Set(drawn).size === drawn.length ? [] : [h.name]; }));
check('a resting place has a line of its own', holds.flatMap((h) => h.dials.filter((d) => h.returns && d.picture && !ghostOf(d.picture, 0.5, 8).length).map((d) => h.name + ' ' + d.name)));
check('a move shows its curve and the running place', apart(seen(moveOf(Array.from({ length: 32 }, (_, i) => i / 31), 0.2)), seen(moveOf(Array(32).fill(0.5), 0.8))) > LEAST_APART && VOLUME_KINDS.length === DIAL_COUNT ? [] : ['the same picture']);

const SIZES = [[370, 480], [430, 260], [760, 560], [820, 700]], still = Array(DIAL_COUNT).fill(0);
const views = panels.flatMap((p) => p.views.map((v) => ({ name: p.name + ' page ' + v.page, panel: p, ...v })));
const overlap = (a, b) => Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x) > 0.5 && Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y) > 0.5;
const wrongTiles = [], lost = [];
for (const view of views) for (const [w, h] of SIZES) {
  const places = dialPlaces(view, w), wired = [...new Set(view.controls.filter((c) => c[5] === 'd').map((c) => c[6]))];
  for (const dial of wired) if (wired.length >= 4 && !places.at[dial]) lost.push(view.name + ' dial ' + (dial + 1));
  for (const growth of [still, ...places.at.flatMap((p, i) => (p ? [still.map((_, k) => (k === i ? 1 : 0))] : []))]) {
    const tiles = still.map((_, i) => tileAt(places, i, growth, { x: 0, y: 0, w, h })).filter((t) => t && t.alpha > 0.02);
    if (tiles.some((t) => t.x < -0.5 || t.y < -0.5 || t.x + t.w > w + 0.5 || t.y + t.h > h + 0.5) || tiles.some((a, i) => tiles.slice(i + 1).some((b) => overlap(a, b)))) wrongTiles.push(view.name + ' ' + w + 'x' + h + ' grown ' + growth.indexOf(1));
    const grown = growth.indexOf(1);
    if (grown >= 0 && tileAt(places, grown, growth, { x: 0, y: 0, w, h }).w < w - 1) wrongTiles.push(view.name + ' dial ' + (grown + 1) + ' does not grow');
  }
}
check('every dial of every controller has its place while something is held', lost);
check('no two dials cover each other, at rest or grown', wrongTiles);

const loopNotes = Array.from({ length: LOOPS }, (_, i) => loopNote(i));
const reached = new Set();
for (const view of views) for (const hold of holds) if (view.controls.some((c) => c[5] === 'n' && opensHold(hold, c[6]))) {
  const places = dialPlaces(view, 370);
  hold.dials.forEach((d, i) => { if (d.picture && places.at[i]) reached.add(hold.name + '/' + i); });
}
check('each hold and each of its dials is found on the instrument', holds.flatMap((h) => h.dials.flatMap((d, i) => (d.picture && !reached.has(h.name + '/' + i) ? [h.name + ' ' + d.name] : []))));
const apc = panels[0].views[0];
check('on the reference controller all eight dials can be reached, the one without a knob in the free place', dialPlaces(apc, 370).at.flatMap((p, i) => (p ? [] : ['dial ' + (i + 1)])));
const roomsApart = [{ loop: true, sum: false }, { loop: false, sum: true }, { loop: false, sum: false }].flatMap((what) => SIZES.filter(([w, h]) => { const r = stageRooms(w, h, what); return r.sum.h > r.dials.y + 0.5 || (what.loop && (r.dials.y + r.dials.h > r.curve.y || r.grown.h > r.curve.y)) || r.dials.y + r.dials.h > h + 0.5; }).map(String));
check('the pictures of a hold and the curve of its loop share the screen', roomsApart);
const sends = holds.find((h) => h.name === 'LOOP').dials.filter((d) => d.follows).map((d) => d.name);
check('a send of a loop fills the screen and has no loop under it', [...(sends.join() === 'DELAY,REVERB' ? [] : ['sends are ' + sends]), ...SIZES.filter(([w, h]) => stageRooms(w, h, { loop: true, sum: false, follows: true }).grown.h !== h).map(String)]);
const shelfPads = [...Array.from({ length: 16 }, (_, place) => loopNote(loopOfPlace(place))), ...shelf.families.map((f) => f.note)];
check('sounds and families lie on twenty pads of the instrument, the first at the top left', [...(new Set(shelfPads).size === 20 ? [] : ['a pad twice']), ...shelfPads.filter((note) => !apc.controls.some((c) => c[5] === 'n' && c[6] === note)).map(String), ...(shelfPads[0] === 34 && shelfPads[15] === 13 && shelfPads[16] === 39 ? [] : [shelfPads.join()])]);
check('the shelf knows what is chosen and is gone without a hold', [[shelfNow(shelf, shelf.soundHold, 1, 17), 1], [shelfNow(shelf, shelf.soundHold, 0, 17), -1], [shelfNow(shelf, shelf.soundHold, 15, 255), 15], [shelfNow(shelf, shelf.kitHold, 3, 22), 3]].flatMap(([now, place], i) => (now?.chosenPlace === place ? [] : ['case ' + i])).concat(shelfNow(shelf, 0xFF, 0, 0xFF) || shelfNow(shelf, shelf.soundHold, -1, 42) ? ['still there'] : []));
const everyFamily = shelf.shelves.flatMap((s) => s.families), lowest = shelf.shelves.map((s) => s.note), deepest = shelfNow(shelf, shelf.soundHold, 10, -1);
check('four shelves lie in the lowest row, each with four families of its own, and a family knows its shelf', [...(lowest.join() === [0, 1, 2, 3].map(loopNote).join() ? [] : ['the shelves are ' + lowest]), ...(new Set(everyFamily).size === 16 ? [] : ['a family twice']), ...(deepest.shelf === 2 && deepest.family === 2 && deepest.families[2] === everyFamily[10] && deepest.first === 160 ? [] : ['the eleventh family is ' + JSON.stringify(deepest)])]);
const page = JSON.parse(readFileSync(new URL('../../web/shelf.json', import.meta.url), 'utf8')), places = [...page.sounds.map((one) => one.number - shelf.firstSound), ...page.more.map((one) => one.place)];
check('the page knows the name and the character of all 256 sounds', [...(new Set(places).size === 256 && Math.max(...places) === 255 ? [] : [new Set(places).size + ' places']), ...[...page.sounds, ...page.more].filter((one) => !one.name || one.look.length !== 3 || one.look.some((v) => !(v >= 0 && v <= 1))).map((one) => one.name)]);
const looks = [...shelf.families.map((_, i) => familyOf(i)), ...[[0.1, 0.1, 0], [0.9, 0.1, 0], [0.1, 0.9, 0], [0.5, 0.9, 1]].map(characterOf)].map(seen);
check('families and characters of sounds look different', looks.flatMap((a, i) => looks.slice(i + 1).flatMap((b, k) => (apart(a, b) < LEAST_APART ? [i + ' and ' + (i + 1 + k)] : []))));
const board = { left: 0, top: 0, right: 390, bottom: 700 };
check('a hold gets the larger room and leaves the instrument picture free', [[[{ left: 0, top: 500, right: 390, bottom: 700 }], 500], [[], 700]].filter(([kept, high]) => { const r = roomFor(board, kept); return r.top !== 0 || r.bottom !== high; }).map(String));
const repeats = holds.find((h) => h.name === 'REPEAT');
check('each of the five repeat buttons opens REPEAT and nothing else does', apc.controls.filter((c) => c[5] === 'n' && opensHold(repeats, c[6]) !== REPEAT_NOTES.includes(c[6])).map((c) => String(c[6])));
const buttons = apc.controls.filter((c) => c[5] === 'n').map((c) => c[6]), silent = [98, 81, ...loopNotes];
check('a touched button says its word only where the print does not', buttons.filter((note) => (wordAtATouch(panels[0].name, note) === '') !== silent.includes(note)).map(String));
check('at rest the loops take the place of the instrument picture', [[{ id: 'loops', h: 8 }, { id: 'mirror', h: 4 }], [{ id: 'transport', h: 2 }, { id: 'loops', h: 6 }, { id: 'arrangements', h: 6 }, { id: 'mirror', h: 4 }], [{ id: 'keys', h: 5 }]].map((blocks) => heightsAtRest(blocks).join()).filter((heights, i) => heights !== ['12,0', '2,10,10,0', '5'][i]));
check('on a phone held wide the picture of the instrument has the whole room while SHIFT is held', heightsAtTheDoor([{ id: 'loops', h: 8 }, { id: 'mirror', h: 4 }]).join() === '0,12' && heightsAtTheDoor([{ id: 'keys', h: 5 }]).join() === '5' ? [] : ['other heights']);
const jobs = SHIFT_JOBS.map((job) => ({ ...job, seen: seen(jobSign(job.sign)) }));
check('everything SHIFT opens has a button on the instrument, a word of its own and a picture of its own', jobs.flatMap((a, i) => [...(buttons.includes(a.note) ? [] : [a.word + ' has no button']), ...(a.word === wordAtATouch(panels[0].name, a.note) ? [a.word + ' is said without SHIFT too'] : []), ...jobs.slice(i + 1).filter((b) => a.word === b.word || a.note === b.note || apart(a.seen, b.seen) < LEAST_APART).map((b) => a.word + ' and ' + b.word)]));
const nothing = { undo: false, synth: false, pattern: false, loops: true }, everything = { undo: true, synth: true, pattern: true, loops: false }, whenPossible = ['Undo', 'Synth', 'Tap tempo', 'Empty arp'];
check('SHIFT lights only what does something now', SHIFT_JOBS.filter((job) => job.works(everything) !== true || job.works(nothing) === whenPossible.includes(job.word)).map((job) => job.word));
check('a turned dial says its word on every page, and an empty one says nothing', DIAL_PAGES.flatMap((page, at) => page.dials.filter((name, i) => dialWordAtATouch(at, false, i) !== name).map((name) => page.name + ' ' + name)));
const named = readFileSync(new URL('../../src/control/dial_names.h', import.meta.url), 'utf8'), kept = [.../kDialsNamed\] = \{([\s\S]*?)\n    \};/.exec(named)[1].matchAll(/\{([^}]*)\}/g)].map(([, row]) => [...row.matchAll(/"([^"]*)"/g)].map(([, name]) => (name === '-' ? '' : name)));
const isShortFor = (short, long) => { let from = 0; const letters = long.toUpperCase(); return !short === !long && [...short.replaceAll(' ', '')].every((letter) => { from = letters.indexOf(letter, from) + 1; return from > 0; }); };
const onThePage = DIAL_PAGES.flatMap((page, at) => [dialLabels(at, false), ...(page.sequence ? [dialLabels(at, true)] : [])]);
check('the page and the keyboard name the same dials on every page', [...(kept.length === onThePage.length && kept.every((row) => row.length === DIAL_COUNT) ? [] : [kept.length + ' rows against ' + onThePage.length]), ...kept.flatMap((row, at) => row.flatMap((short, i) => (isShortFor(short, onThePage[at]?.[i] ?? '') ? [] : ['row ' + at + ' dial ' + (i + 1) + ': ' + short + ' against ' + onThePage[at]?.[i]])))]);
check('an unknown page of dials has no names', dialLabels(DIAL_PAGES.length, false).length || dialWordAtATouch(DIAL_PAGES.length, false, 0) ? ['a name'] : []);
const synthDials = ['CUTOFF', 'RESONANCE', 'ATTACK', 'DECAY', 'RELEASE', 'MOTION', 'WIDTH', 'SPACE'];
check('the synth pages show the current sound\'s dials and other pages keep their own', dialLabels(5, false, synthDials)[0] === 'CUTOFF' && dialWordAtATouch(6, false, 7, synthDials) === 'SPACE' && dialLabels(0, false, synthDials)[0] === 'Reverb' && dialLabels(5, false).length === 8 ? [] : ['synth dial names']);
const part = (name, result, found) => ({ name, result, found }), notYet = 'not reached';
const running = selfTestShown({ state: 'running', ask: '', parts: [part('clock', 'good', 'steady'), part('memory', 'not tested', notYet), part('link', 'not tested', notYet)] });
const asks = (ask) => selfTestShown({ state: 'asks', ask, parts: [part('lights', 'not tested', notYet)] }).answers.map(([label]) => label).join();
const closed = selfTestShown({ state: 'done', ask: '', parts: [part('clock', 'not tested', 'loops are there'), part('memory', 'not tested', 'loops are there')] }), over = selfTestShown({ state: 'done', ask: '', parts: [part('clock', 'good', 'steady'), part('sound', 'bad', 'silent')] });
check('the self test shows what runs now, what it asks, with the answers that fit, and one reason once', [
  [running.ask === 'Testing: memory' && running.rows.map((r) => r.text + r.mood).join() === 'Steadygood,Now,–' && !running.start, 'running'],
  [asks('Did you hear it?') === 'Yes,No' && asks('Press every pad once') === 'Done', 'answers'],
  [closed.ask === 'Loops are there' && !closed.rows.length && closed.start === 'Test again', 'not begun'],
  [over.rows.map((r) => r.mood).join() === 'good,bad' && !over.ask && !over.answers.length, 'over'],
  [selfTestShown({ state: 'idle', ask: '', parts: [] }).start === 'Start the self test', 'idle'],
].flatMap(([good, name]) => (good ? [] : [name])));
const counter = (value, limit, unit = '', since = 'start') => counterShown({ name: 'longest block', value, unit, limit, since });
check('a counter over its limit is marked, and time is told in milliseconds', [
  [counter(1, 0).mood === 'bad' && counter(0, 0).mood === '' && counter(9, null).mood === '', 'mood'],
  [counter(1900, 2667, 'us', 'minute').text === '1.90 of 2.67 ms' && counter(1900, 2667, 'us', 'minute').label === 'Longest block, last minute' && counter(1200, 0).text === '1,200', 'text'],
].flatMap(([good, name]) => (good ? [] : [name])));
process.exit(failures ? 1 : 0);
