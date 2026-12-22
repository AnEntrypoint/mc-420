import { call, wire, on, onBinary, setMonitor, emit } from './wire.js';
import { CONTROLS, controlAt, controlOf, noteName, pitchName } from './catalog.js';
import { undoAction } from './setup.js';
import { holdable } from './surface.js';
import { el, toast, trouble, saveFile, pickFile, sheet } from './dom.js';

const MODES = [['direct', 'Knob with an end stop, or a fader'], ['rel2s', 'Endless knob (1 up, 127 down)'], ['relsigned', 'Endless knob (1 up, 65 down)'], ['reloffset', 'Endless knob (65 up, 63 down)'], ['ignore', 'Do nothing']];

onBinary(5, (data) => {
  const v = new DataView(data), text = new TextDecoder();
  for (let at = 1; at + 48 <= data.byteLength; at += 48) {
    const b = new Uint8Array(data, at + 8, 40), kind = b[2] & 0xF0;
    emit('midi', { at: Number(v.getBigInt64(at, true)), mapped: b[1], type: kind === 0xB0 ? 'cc' : kind === 0x90 || kind === 0x80 ? 'note' : 'other', pressed: kind === 0xB0 || (kind === 0x90 && b[4] > 0), channel: b[2] & 15, number: b[3], value: b[4],
      outType: (b[5] & 0xF0) === 0xB0 ? 'cc' : 'note', outChannel: b[5] & 15, outNumber: b[6], controller: text.decode(b.subarray(8, 40)).split('\0')[0] });
  }
});

const parseMap = (text) => text.split('\n').map((l) => /^([^|]+)\|(note|cc) (\d+) (\d+) (note|cc) (\d+) (\d+) (\w+)$/.exec(l.trim())).filter(Boolean).map((m) => ({ controller: m[1], type: m[2], channel: +m[3], number: +m[4], outType: m[5], outChannel: +m[6], outNumber: +m[7], mode: m[8] }));
const mapText = (rows) => rows.map((r) => [r.controller + '|' + r.type, r.channel, r.number, r.outType, r.outChannel, r.outNumber, r.mode].join(' ') + '\n').join('');
const inputName = (r) => (r.type === 'cc' ? 'Knob ' + r.number : 'Key ' + noteName(r.number)) + ', channel ' + (r.channel + 1);
const outputName = (type, channel, number) => controlAt(type, channel, number)?.label ?? (channel === 1 && type === 'note' ? 'Keys ' + noteName(number) : type === 'cc' ? 'Control ' + number : 'Pad ' + number);
const sameInput = (a, b) => a.controller === b.controller && a.type === b.type && a.channel === b.channel && a.number === b.number;

export function mappingView(wanted = '') {
  let rows = [], learning = null;
  const list = el('div'), feed = el('ol.feed'), root = el('section.page');
  const recent = [];
  const save = async (next, label) => { rows = next; await call('map.set', { text: mapText(rows), label }); toast(label, undoAction()); };

  function show() {
    const by = Map.groupBy ? Map.groupBy(rows, (r) => r.controller) : rows.reduce((m, r) => m.set(r.controller, [...(m.get(r.controller) ?? []), r]), new Map());
    list.replaceChildren(...(rows.length ? [...by].map(([controller, own]) => el('section', {}, el('header.section-head', {}, el('h3', {}, controller), holdable(el('button.danger', {}, 'Clear'), 'clear the map of ' + controller, () => save(rows.filter((r) => r.controller !== controller), 'Cleared the map of ' + controller).then(show).catch(trouble))),
      el('ul.rows', {}, own.map((r) => el('li', {}, el('span', {}, outputName(r.outType, r.outChannel, r.outNumber), el('small', {}, inputName(r))),
        r.type === 'cc' && r.outType === 'cc' ? el('select', { ariaLabel: 'How this knob turns', onchange: (e) => save(rows.map((x) => (x === r ? { ...r, mode: e.target.value } : x)), 'Changed ' + inputName(r)).catch(trouble) }, MODES.map(([v, t]) => el('option', { value: v, selected: v === r.mode }, t))) : null,
        holdable(el('button.danger', {}, 'Remove'), 'remove ' + inputName(r), () => save(rows.filter((x) => x !== r), 'Removed ' + inputName(r)).then(show).catch(trouble))))))) : [el('p.hint', {}, 'Known controllers work without a map. Teach the MC-420 a key or knob to change what it does.')]));
  }

  function learn(control) {
    const said = el('p.learn', {}, 'Now press the key or turn the knob on your controller.');
    const dialog = sheet('Teach ' + control.label, () => el('div', {}, said, el('p.hint', {}, 'The control still does its old job while you teach it.')));
    learning = { control, done: async (m) => {
      learning = null;
      const row = { controller: m.controller, type: m.type, channel: m.channel, number: m.number, outType: control.cc === undefined ? 'note' : 'cc', outChannel: 0, outNumber: control.cc ?? control.note, mode: 'direct' };
      dialog.close();
      await save([...rows.filter((r) => !sameInput(r, row)), row], inputName(row) + ' is now ' + control.label);
      show();
    } };
    dialog.addEventListener('close', () => { learning = null; });
  }

  function choose() {
    const groups = [...new Set(CONTROLS.map((c) => c.group))];
    sheet('What should it control?', (close) => el('div', {}, groups.map((g) => el('section', {}, el('h3', {}, g), el('div.choices.small', {}, CONTROLS.filter((c) => c.group === g).map((c) => el('button', { onclick: () => { close(); learn(c); } }, c.label)))))));
  }

  const incoming = (m) => {
    if (m.type === 'other') return;
    if (learning && m.pressed) { learning.done(m).catch(trouble); return; }
    recent.unshift(m);
    recent.length = Math.min(recent.length, 14);
    feed.replaceChildren(...recent.map((r) => el('li', { 'data-mapped': r.mapped }, el('span', {}, r.controller || 'Controller'), el('span', {}, (r.type === 'cc' ? 'Knob ' + r.number : pitchName(r.number) + ' ' + r.number) + ' = ' + r.value), el('span', {}, r.mapped ? outputName(r.outType, r.outChannel, r.outNumber) + (r.mapped === 2 ? ' (your map)' : '') : 'Not used'))));
  };

  async function build() {
    if (!wire.paired) { root.replaceChildren(el('div.empty', {}, el('p', {}, 'Pair this browser to map controllers.'), el('button.main', { onclick: () => document.dispatchEvent(new CustomEvent('needpair')) }, 'Pair this browser'))); return; }
    rows = parseMap(await call('map.get'));
    root.replaceChildren(
      el('section', {}, el('header.section-head', {}, el('h2', {}, 'Controller map'), el('button.main', { onclick: choose }, 'Teach a control')), list,
        el('div.row', {}, el('button', { onclick: () => saveFile('mc-420-controller-map.json', JSON.stringify({ mc420map: 1, rows }, null, 1)) }, 'Export'), el('button', { onclick: async () => {
          const [file] = await pickFile('.json,application/json');
          if (!file) return;
          try {
            const given = JSON.parse(await file.text());
            const good = parseMap(mapText(given.rows));
            if (given.mc420map !== 1 || !good.length) throw new Error();
            await save([...rows.filter((r) => !good.some((g) => sameInput(g, r))), ...good], 'Imported ' + good.length + ' controls');
            show();
          } catch (e) { toast(e.message || 'That file is not a controller map'); }
        } }, 'Import'))),
      el('section', {}, el('h2', {}, 'Arriving now'), el('p.hint', {}, 'Play something on a controller to see what the MC-420 receives.'), feed));
    show();
    const control = controlOf(wanted);
    wanted = '';
    if (control) learn(control);
  }
  setMonitor(true);
  const again = () => build().catch(trouble), stops = [on('midi', incoming), on('access', again), on('map', () => { if (!learning) again(); }), () => setMonitor(false)];
  again();
  return { node: root, stop: () => stops.forEach((s) => s()) };
}
