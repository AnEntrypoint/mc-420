import { call, wire, on, kept } from './wire.js';
import { frame } from './link.js';
import { BLOCKS } from './blocks.js';
import { eachDraw, press, release, releaseAll, setSustain } from './surface.js';
import { NOTE } from './catalog.js';
import { el, sheet, toast, trouble } from './dom.js';

const block = (id, w, h) => ({ id, w, h });
const STANDARD = {
  phone: [
    { name: 'Loops', blocks: [block('transport', 12, 3), block('loops', 12, 9)] },
    { name: 'Sound', blocks: [block('dials', 12, 7), block('modes', 12, 5)] },
    { name: 'Keys', blocks: [block('drums', 12, 7), block('keys', 12, 5)] },
    { name: 'Set', blocks: [block('arrangements', 12, 5), block('sampler', 12, 2), block('time', 12, 2), block('saved', 12, 3)] },
  ],
  phoneWide: [
    { name: 'Loops', blocks: [block('loops', 8, 12), block('transport', 4, 12)] },
    { name: 'Sound', blocks: [block('dials', 8, 12), block('modes', 4, 12)] },
    { name: 'Keys', blocks: [block('keys', 12, 12)] },
    { name: 'Drums', blocks: [block('drums', 8, 12), block('sampler', 4, 5), block('time', 4, 7)] },
    { name: 'Set', blocks: [block('arrangements', 6, 12), block('saved', 6, 12)] },
  ],
  tablet: [
    { name: 'Loops', blocks: [block('transport', 12, 2), block('loops', 8, 6), block('arrangements', 4, 6), block('dials', 12, 4)] },
    { name: 'Play', blocks: [block('drums', 6, 7), block('modes', 6, 3), block('time', 6, 2), block('sampler', 6, 2), block('keys', 12, 5)] },
    { name: 'Set', blocks: [block('saved', 6, 12), block('beat', 6, 4), block('grid', 6, 8)] },
  ],
  laptop: [
    { name: 'Everything', blocks: [block('loops', 5, 7), block('arrangements', 2, 7), block('dials', 5, 4), block('modes', 5, 3), block('transport', 7, 2), block('sampler', 2, 2), block('time', 3, 2), block('drums', 4, 3), block('keys', 8, 3)] },
    { name: 'Loops', blocks: [block('loops', 9, 10), block('saved', 3, 10), block('transport', 12, 2)] },
    { name: 'Keys', blocks: [block('dials', 12, 4), block('drums', 4, 8), block('keys', 8, 8)] },
  ],
};
const shapeNow = () => (innerWidth < 600 ? 'phone' : innerHeight < 520 ? 'phoneWide' : innerWidth < 1100 ? 'tablet' : 'laptop');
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
  let shape = shapeNow(), page = 0, live = [], editing = false;
  const tabs = el('div.page-tabs', { role: 'tablist' }), board = el('div.board');
  const root = el('section.play', {}, board, tabs);
  const pages = () => pagesOf(shape);
  const own = () => { if (!usable(mine[shape])) mine[shape] = copy(STANDARD[shape]); return mine[shape]; };

  const stopBlocks = () => { releaseAll(); for (const b of live) b.stop?.(); live = []; };
  function place(node, b) { node.style.gridColumn = 'span ' + b.w; node.style.gridRow = 'span ' + b.h; }

  function editTools(node, b, at) {
    const change = (run) => () => { run(own()[page].blocks); keepLayouts().catch(trouble); build(); };
    const step = (key, by) => change((list) => { list[at][key] = Math.max(key === 'w' ? 2 : 1, Math.min(12, list[at][key] + by)); });
    node.append(el('div.edit-tools', {},
      el('strong', {}, BLOCKS[b.id].title),
      el('div', {}, el('button', { onclick: step('w', -1), ariaLabel: 'Narrower' }, '−'), el('span', {}, 'Width ' + b.w), el('button', { onclick: step('w', 1), ariaLabel: 'Wider' }, '+')),
      el('div', {}, el('button', { onclick: step('h', -1), ariaLabel: 'Shorter' }, '−'), el('span', {}, 'Height ' + b.h), el('button', { onclick: step('h', 1), ariaLabel: 'Taller' }, '+')),
      el('div', {}, el('button', { onclick: change((list) => { if (at) list.splice(at - 1, 0, list.splice(at, 1)[0]); }) }, 'Earlier'), el('button', { onclick: change((list) => { list.splice(at + 1, 0, list.splice(at, 1)[0]); }) }, 'Later'), el('button.danger', { onclick: change((list) => list.splice(at, 1)) }, 'Remove'))));
  }

  function addBlock() {
    sheet('Add to this page', (close) => el('div.choices', {}, Object.entries(BLOCKS).map(([id, b]) => el('button', { onclick: () => { own()[page].blocks.push(block(id, 6, 4)); keepLayouts().catch(trouble); close(); build(); } }, b.title))));
  }

  function showTabs() {
    const list = pages();
    tabs.replaceChildren(...list.map((p, i) => el('button', { role: 'tab', ariaSelected: String(i === page), onclick: () => { page = i; build(); } }, p.name)),
      ...(editing ? [
        el('button.quiet', { onclick: () => { own().push({ name: 'Page ' + (own().length + 1), blocks: [] }); page = own().length - 1; keepLayouts().catch(trouble); build(); } }, 'Add page'),
        list.length > 1 ? el('button.quiet', { onclick: () => { own().splice(page, 1); page = 0; keepLayouts().catch(trouble); build(); } }, 'Remove page') : null,
        el('button.quiet', { onclick: addBlock }, 'Add controls'),
        el('button.quiet', { onclick: () => { delete mine[shape]; page = 0; keepLayouts().catch(trouble); build(); toast('Standard layout restored'); } }, 'Standard layout'),
      ].filter(Boolean) : []),
      el('button.quiet.edit', { onclick: () => { editing = !editing; document.body.classList.toggle('editing', editing); build(); } }, editing ? 'Done' : 'Edit layout'));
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
      if (editing) editTools(node, b, at);
      return node;
    }));
    if (!blocks.length) board.append(el('p.hint', {}, 'This page is empty. Choose Edit layout, then Add controls.'));
    showTabs();
    if (frame.arrived) for (const b of live) b.frame?.();
  }

  const resized = () => { const now = shapeNow(); if (now !== shape) { shape = now; page = 0; build(); } };
  addEventListener('resize', resized);
  const stops = [
    on('frame', () => { for (const b of live) b.frame?.(); }),
    on('access', () => fetchLayouts().then((changed) => { if (changed) build(); }).catch(() => null)),
    eachDraw((beat) => { for (const b of live) b.draw?.(beat); }),
    () => removeEventListener('resize', resized),
    () => document.body.classList.remove('editing'),
  ];
  build();
  fetchLayouts().then((changed) => { if (changed) build(); }).catch(() => null);
  return { node: root, stop() { stopBlocks(); stops.forEach((s) => s()); } };
}
