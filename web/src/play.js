import { call, wire, on, kept } from './wire.js';
import { frame } from './link.js';
import { BLOCKS } from './blocks.js';
import { eachDraw, press, release, releaseAll, setSustain, holdable, pressedHere, touch } from './surface.js';
import { NOTE, dialWordAtATouch, wordAtATouch } from './catalog.js';
import { el, setText, sheet, toast, trouble } from './dom.js';
import { heldNow, holdStage, instrumentReady, panelNow } from './mirror.js';
import { shiftDoor, shiftIsDown } from './shift.js';
import { heightsAtRest, heightsAtTheDoor, roomFor } from './places.js';

const block = (id, w, h) => ({ id, w, h });
const STANDARD = {
  phone: [
    { name: 'Loops', blocks: [block('loops', 12, 8), block('mirror', 12, 4)] },
    { name: 'Sound', blocks: [block('dials', 12, 5), block('modes', 12, 4), block('transport', 12, 3)] },
    { name: 'Keys', blocks: [block('drums', 12, 7), block('keys', 12, 5)] },
    { name: 'Set', blocks: [block('arrangements', 12, 5), block('sampler', 12, 2), block('time', 12, 2), block('saved', 12, 3)] },
  ],
  phoneWide: [
    { name: 'Loops', blocks: [block('loops', 12, 8), block('mirror', 12, 4)] },
    { name: 'Sound', blocks: [block('dials', 8, 8), block('modes', 4, 8), block('transport', 12, 4)] },
    { name: 'Keys', blocks: [block('keys', 12, 12)] },
    { name: 'Drums', blocks: [block('drums', 8, 12), block('sampler', 4, 5), block('time', 4, 7)] },
    { name: 'Set', blocks: [block('arrangements', 6, 12), block('saved', 6, 12)] },
  ],
  tablet: [
    { name: 'Loops', blocks: [block('transport', 12, 2), block('loops', 8, 6), block('arrangements', 4, 6), block('mirror', 12, 4)] },
    { name: 'Play', blocks: [block('drums', 6, 7), block('modes', 6, 3), block('time', 6, 2), block('sampler', 6, 2), block('keys', 12, 5)] },
    { name: 'Set', blocks: [block('saved', 6, 12), block('beat', 6, 4), block('grid', 6, 8)] },
  ],
  laptop: [
    { name: 'Everything', blocks: [block('loops', 5, 7), block('dials', 7, 4), block('arrangements', 2, 3), block('modes', 5, 3), block('mirror', 5, 5), block('transport', 7, 2), block('drums', 3, 3), block('keys', 4, 3)] },
    { name: 'Loops', blocks: [block('loops', 9, 10), block('saved', 3, 10), block('transport', 12, 2)] },
    { name: 'Keys', blocks: [block('dials', 12, 4), block('drums', 4, 8), block('keys', 8, 8)] },
  ],
};
const shapeNow = () => (innerWidth < 600 ? 'phone' : innerHeight < 520 ? 'phoneWide' : innerWidth < 1100 ? 'tablet' : 'laptop');
const WORD_STAYS_MS = 900, OWN_TURN_MS = 400;
const copy = (value) => JSON.parse(JSON.stringify(value));
const usable = (pages) => Array.isArray(pages) && pages.length && pages.every((p) => Array.isArray(p.blocks) && p.blocks.every((b) => BLOCKS[b.id]));

let mine = kept.get('layouts', {});
const ownKey = () => kept.get('key')?.id;
const pagesOf = (shape) => (usable(mine[shape]) ? mine[shape] : STANDARD[shape]);

async function keepLayouts() {
  kept.set('layouts', mine);
  if (!wire.paired || !ownKey()) return;
  const all = JSON.parse((await call('layouts.get')) ?? '{}');
  all[ownKey()] = mine;
  await call('layouts.set', { text: JSON.stringify(all) });
}
async function fetchLayouts() {
  if (!wire.paired || !ownKey() || Object.keys(mine).length) return false;
  const all = JSON.parse((await call('layouts.get')) ?? '{}');
  if (!all[ownKey()]) return false;
  mine = all[ownKey()];
  kept.set('layouts', mine);
  return true;
}

const COMPUTER_KEYS = 'awsedftgyhujkolp;';
export function computerKeys() {
  const typing = (e) => e.target.closest?.('input, select, textarea, dialog') || e.metaKey || e.ctrlKey || e.altKey;
  const act = (e, down) => {
    if (typing(e) || !wire.paired || document.body.dataset.view !== 'play') return;
    const at = COMPUTER_KEYS.indexOf(e.key.toLowerCase());
    if (e.key === 'Shift') { if (down) press(NOTE.shift); else release(NOTE.shift); } else if (e.key === 'Tab') return;
    else if (e.code === 'Space' && !e.target.closest?.('button, [role=slider]')) { e.preventDefault(); setSustain(down); } else if (at >= 0) { const note = kept.get('octave', 4) * 12 + at; if (down) press(note, 100, 1); else release(note, 1); }
  };
  addEventListener('keydown', (e) => { if (!e.repeat) act(e, true); });
  addEventListener('keyup', (e) => act(e, false));
}

export function playView() {
  let shape = shapeNow(), page = 0, live = [], editing = false, chosen = -1;
  const tabs = el('div.page-tabs', { role: 'tablist' }), board = el('div.board');
  const bar = el('div.edit-bar', { hidden: true }), stage = holdStage(), saidWord = el('span'), amount = el('i.touch-amount'), word = el('p.touch-word', { hidden: true, ariaLive: 'polite' }, amount, saidWord), door = shiftDoor(), root = el('section.play', {}, board, bar, tabs, word, stage.node);
  let settled = null, wordUntil = 0, handTurns = null, turned = -1, wasShift = false;
  const pages = () => pagesOf(shape);
  const own = () => { if (!usable(mine[shape])) mine[shape] = copy(STANDARD[shape]); return mine[shape]; };

  const stopBlocks = () => { releaseAll(); for (const b of live) b.stop?.(); live = []; };
  function place(node, b) { node.style.gridColumn = 'span ' + b.w; node.style.gridRow = 'span ' + b.h; }

  const change = (run) => { run(own()[page].blocks); keepLayouts().catch(trouble); build(); };
  const chosenBlock = () => pages()[page].blocks[chosen];
  const resize = (key, by) => change((list) => { list[chosen][key] = Math.max(key === 'w' ? 2 : 1, Math.min(12, list[chosen][key] + by)); });
  const moveTo = (to) => { if (to < 0 || to >= pages()[page].blocks.length || to === chosen) return; const from = chosen; chosen = to; change((list) => { list.splice(to, 0, list.splice(from, 1)[0]); }); };

  function editCover(node, at) {
    const corner = el('i.edit-corner'), cover = el('button.edit-cover', { type: 'button', ariaPressed: String(at === chosen) }, el('strong', {}, BLOCKS[pages()[page].blocks[at].id].title), corner);
    let hold = null;
    cover.addEventListener('pointerdown', (e) => {
      cover.setPointerCapture(e.pointerId);
      const cell = { w: (board.clientWidth - 20 + 10) / 12, h: (board.clientHeight - 12 + 10) / Math.max(12, getComputedStyle(board).gridTemplateRows.split(' ').length) };
      hold = { corner: e.target === corner, x: e.clientX, y: e.clientY, cell, b: { ...pages()[page].blocks[at] }, moved: false };
    });
    cover.addEventListener('pointermove', (e) => {
      if (!hold) return;
      const dx = e.clientX - hold.x, dy = e.clientY - hold.y;
      if (Math.hypot(dx, dy) > 8) hold.moved = true;
      if (!hold.moved) return;
      if (hold.corner) {
        hold.next = { w: Math.max(2, Math.min(12, hold.b.w + Math.round(dx / hold.cell.w))), h: Math.max(1, Math.min(12, hold.b.h + Math.round(dy / hold.cell.h))) };
        place(node, hold.next);
      } else node.style.translate = dx + 'px ' + dy + 'px';
    });
    cover.addEventListener('pointerup', (e) => {
      const done = hold;
      hold = null;
      chosen = at;
      if (done?.next) { change((list) => Object.assign(list[at], done.next)); return; }
      if (done?.moved && !done.corner) {
        cover.style.pointerEvents = node.style.pointerEvents = 'none';
        corner.style.pointerEvents = 'none';
        const over = document.elementFromPoint(e.clientX, e.clientY)?.closest('.block');
        const to = [...board.children].indexOf(over);
        if (to >= 0 && to !== at) { moveTo(to); return; }
      }
      build();
    });
    cover.addEventListener('pointercancel', () => { hold = null; build(); });
    cover.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); chosen = at; build(); board.children[at].querySelector('.edit-cover')?.focus(); } });
    node.append(cover);
  }

  function editBar() {
    const b = chosenBlock();
    const step = (label, name, run) => el('button', { type: 'button', ariaLabel: name, onclick: run }, label);
    bar.hidden = !editing;
    bar.replaceChildren(...(b ? [
      el('strong', {}, BLOCKS[b.id].title),
      el('span.stepper', {}, step('−', 'Narrower', () => resize('w', -1)), 'Width ' + b.w, step('+', 'Wider', () => resize('w', 1))),
      el('span.stepper', {}, step('−', 'Shorter', () => resize('h', -1)), 'Height ' + b.h, step('+', 'Taller', () => resize('h', 1))),
      el('span.stepper', {}, step('Earlier', 'Move earlier', () => moveTo(chosen - 1)), step('Later', 'Move later', () => moveTo(chosen + 1))),
      holdable(el('button.danger', { type: 'button' }, 'Remove'), 'remove this block', () => { const at = chosen; chosen = -1; change((list) => list.splice(at, 1)); }, { whileEditing: true }),
    ] : [el('span', {}, 'Choose a block to change it. Drag it to move it, drag its corner to resize it.')]));
  }

  function addBlock() {
    sheet('Add to this page', (close) => el('div.choices', {}, Object.entries(BLOCKS).map(([id, b]) => el('button', { onclick: () => { chosen = own()[page].blocks.length; close(); change((list) => list.push(block(id, 6, 4))); } }, b.title))));
  }

  function showTabs() {
    const list = pages();
    tabs.replaceChildren(...list.map((p, i) => el('button', { role: 'tab', ariaSelected: String(i === page), onclick: () => { page = i; chosen = -1; build(); } }, p.name)),
      ...(editing ? [
        el('button.quiet', { onclick: () => { own().push({ name: 'Page ' + (own().length + 1), blocks: [] }); page = own().length - 1; keepLayouts().catch(trouble); build(); } }, 'Add page'),
        list.length > 1 ? holdable(el('button.quiet', {}, 'Remove page'), 'remove this page', () => { own().splice(page, 1); page = 0; keepLayouts().catch(trouble); build(); }, { whileEditing: true }) : null,
        el('button.quiet', { onclick: addBlock }, 'Add controls'),
        holdable(el('button.quiet', {}, 'Standard layout'), 'go back to the standard layout', () => { delete mine[shape]; page = 0; keepLayouts().catch(trouble); build(); toast('Standard layout restored'); }, { whileEditing: true }),
      ].filter(Boolean) : []),
      el('button.quiet.edit', { onclick: () => { editing = !editing; chosen = -1; document.body.classList.toggle('editing', editing); build(); } }, editing ? 'Done' : 'Edit layout'));
  }

  function build() {
    stopBlocks();
    page = Math.min(page, pages().length - 1);
    const blocks = pages()[page].blocks;
    board.replaceChildren(...blocks.map((b, at) => {
      const made = BLOCKS[b.id].build();
      live.push(made);
      const node = el('div.block.b-' + b.id, { ariaLabel: BLOCKS[b.id].title, role: 'group' }, made.node);
      place(node, b);
      if (editing) editCover(node, at);
      return node;
    }));
    if (!blocks.length) board.append(el('p.hint', {}, 'This page is empty. Choose Edit layout, then Add controls.'));
    showTabs();
    editBar();
    settled = null;
    settle();
    if (frame.arrived) for (const b of live) b.frame?.();
  }

  const heightsOf = { rest: heightsAtRest, door: heightsAtTheDoor, whole: (blocks) => blocks.map((b) => b.h) };
  function roomsNow() {
    if (editing || !frame.arrived || !frame.hasController() || stage.holding() !== null) return 'whole';
    return !shiftIsDown() ? 'rest' : shape === 'phoneWide' ? 'door' : 'whole';
  }
  function settle() {
    const now = roomsNow();
    if (now === settled) return;
    settled = now;
    const blocks = pages()[page].blocks, heights = heightsOf[now](blocks);
    blocks.forEach((b, at) => {
      const node = board.children[at];
      node.hidden = !heights[at];
      place(node, { w: b.w, h: heights[at] || b.h });
    });
  }

  function touchedNow() {
    const panel = panelNow()?.panel.name, down = shiftIsDown();
    for (let note = 0; note < 128; note++) {
      if (!frame.padDown(note) || pressedHere(note)) continue;
      const said = down ? door.wordAt(note) : wordAtATouch(panel, note);
      if (said) return said;
    }
    return '';
  }
  function dialTurnedNow() {
    const before = handTurns;
    handTurns = frame.handTurns();
    return before !== null && before !== handTurns && performance.now() - touch.dialSentAt > OWN_TURN_MS ? frame.turnedDial() : -1;
  }
  function sayTouched() {
    const now = performance.now(), dialNow = dialTurnedNow(), free = frame.hasController() && !heldNow();
    const page = frame.dialPage(), synthDials = page === 5 || page === 6 ? Array.from({ length: 8 }, (_, i) => frame.synthDial(i)) : null;
    const dialWord = free && dialNow >= 0 ? dialWordAtATouch(page, frame.flag('pattern'), dialNow, synthDials) : '', said = dialWord || (free ? touchedNow() : '');
    if (said) { turned = dialWord ? dialNow : -1; setText(saidWord, said); wordUntil = now + WORD_STAYS_MS; }
    if (heldNow() || (wasShift !== shiftIsDown() && !said)) wordUntil = 0;
    wasShift = shiftIsDown();
    word.hidden = now > wordUntil;
    word.classList.toggle('above', shiftIsDown());
    amount.style.transform = 'scaleX(' + (turned >= 0 ? frame.dial(turned) : 0).toFixed(3) + ')';
    door.frame();
  }

  function giveRoom() {
    const holding = stage.holding() !== null;
    document.body.classList.toggle('holding', holding);
    const stays = (id) => (id === 'mirror' && shape !== 'phoneWide') || (id === 'loops' && shape === 'laptop');
    const kept = [...board.children].filter((node, at) => node.classList.contains('block') && stays(pages()[page].blocks[at].id));
    for (const node of board.children) node.classList.toggle('gives-way', holding && !kept.includes(node));
    if (!holding) return;
    const area = board.getBoundingClientRect(), whole = { left: 0, top: shape === 'phone' ? 0 : area.top, right: area.right, bottom: area.bottom };
    if (shape !== 'phone') whole.left = area.left;
    const room = roomFor(whole, kept.map((node) => node.getBoundingClientRect()));
    for (const [key, value] of Object.entries({ left: room.left, top: room.top, width: room.right - room.left, height: room.bottom - room.top })) stage.node.style[key] = value + 'px';
  }
  const onFrame = () => { const changed = stage.frame(); settle(); if (changed) giveRoom(); sayTouched(); for (const b of live) b.frame?.(); };

  const resized = () => { const now = shapeNow(); if (now !== shape) { shape = now; page = 0; build(); } giveRoom(); };
  addEventListener('resize', resized);
  const stops = [
    on('frame', onFrame),
    on('access', () => fetchLayouts().then((changed) => { if (changed) build(); }).catch(() => null)),
    eachDraw((beat) => { stage.draw(beat); if (!document.body.classList.contains('holding') || shape === 'laptop') for (const b of live) b.draw?.(beat); }),
    () => removeEventListener('resize', resized),
    () => document.body.classList.remove('editing', 'holding'),
    () => stage.stop(),
  ];
  build();
  globalThis.mc420.stage = stage;
  instrumentReady.then(() => { if (frame.arrived) onFrame(); });
  fetchLayouts().then((changed) => { if (changed) build(); }).catch(() => null);
  return { node: root, stop() { stopBlocks(); stops.forEach((s) => s()); } };
}
