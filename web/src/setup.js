import { call, wire, on, kept } from './wire.js';
import { frame } from './link.js';
import { CONTROLS } from './catalog.js';
import { el, toast, trouble, ask, saveFile, pickFile, setText } from './dom.js';

let schema = null;
const loadSchema = async () => (schema ??= await (await fetch('/settings.json')).json());
const hasBluetooth = () => frame.arrived && frame.bleRadio() > 0;
const agoText = (s) => (s < 60 ? 'just now' : s < 3600 ? Math.floor(s / 60) + ' min ago' : Math.floor(s / 3600) + ' h ago');

export const undoAction = (id = 0) => ({ label: 'Undo', run: () => call('undo', { id }).then((label) => toast('Undone: ' + label)).catch(trouble) });

export async function restartSound() {
  if (!(await ask('Restart the sound?', 'Sound stops for about two seconds. Your loops stay.', 'Restart sound'))) return;
  toast('Restarting the sound');
  await call('sound.restart');
  wire.stale = false;
}

function field(item, now, save) {
  const value = now.value ?? item.default;
  if (item.type === 'choice') {
    if (item.choices.length === 2 && item.choices[0][1] === 'On') {
      const on = item.choices[0][0], box = el('input.switch', { type: 'checkbox', role: 'switch', checked: value === on || (value === 'true' && on === '1'), ariaLabel: item.label, onchange: () => save(box.checked ? on : item.choices[1][0]) });
      return box;
    }
    const known = item.choices.some((c) => c[0] === value) ? item.choices : [[value, value || 'Not set'], ...item.choices];
    const list = el('select', { ariaLabel: item.label, onchange: () => save(list.value) }, known.map(([v, text]) => el('option', { value: v, selected: v === value }, text)));
    return list;
  }
  if (item.slider) {
    const text = el('span.value', {}, (value / 1000).toFixed(1) + ' ms');
    let last = 0, timer = 0;
    const send = () => { last = Date.now(); save(slider.value, true); };
    const slider = el('input', { type: 'range', min: item.min, max: item.max, step: item.step, value, ariaLabel: item.label, oninput: () => { setText(text, (slider.value / 1000).toFixed(1) + ' ms'); clearTimeout(timer); timer = setTimeout(send, Math.max(0, 200 - (Date.now() - last))); } });
    return el('span.slider', {}, slider, text);
  }
  const number = item.type !== 'text';
  const input = el('input', { type: number ? 'number' : 'text', value, min: item.min, max: item.max, step: item.step ?? (number ? 1 : null), ariaLabel: item.label, inputMode: number ? 'decimal' : 'text', onchange: () => save(input.value.trim() || item.default) });
  return el('span.with-unit', {}, input, item.unit ? el('span.unit', {}, item.unit) : null);
}

function settingRow(item, now, refresh) {
  const save = async (value, quiet = false) => {
    try {
      const { change } = await call('settings.set', { values: { [item.key]: value }, label: 'Changed ' + item.label });
      if (!quiet) toast(item.label + ' saved', undoAction(change));
    } catch (e) { trouble(e); refresh(); }
  };
  return el('div.setting', { id: 'set-' + item.key }, el('div.setting-text', {}, el('strong', {}, item.label), item.help ? el('p', {}, item.help) : null,
    now.changed ? el('button.link', { onclick: () => save('').then(refresh) }, 'Back to standard') : null), field(item, now, save));
}

const rateText = (rates) => { const top = Math.max(...rates.split(',').map(Number)); return top > 0 ? 'up to ' + top / 1000 + ' kHz' : ''; };
async function audioSetups() {
  const { chosen, setups, cards } = await call('audio.list');
  const list = el('div.choices', {}, setups.map((s) => el('button', { ariaPressed: String(s.name === chosen), onclick: async () => {
    if (s.name === chosen || !(await ask('Use ' + s.name + '?', 'The device has to restart to change its audio hardware. Save your performance first: loops are lost.', 'Use and restart', true))) return;
    try { await call('audio.set', { name: s.name }); await call('device.reboot'); toast('Restarting the device'); } catch (e) { trouble(e); }
  } }, s.name, el('small', {}, [s.hat === '-' ? '' : s.hat, rateText(s.rates)].filter(Boolean).join(', ')))));
  const found = cards.split('\n').filter((l) => /^\s*\d+ \[/.test(l)).map((l) => l.split(' - ')[1] ?? l.trim());
  return el('div', {}, list, el('p.hint', {}, found.length ? 'Plugged in now: ' + found.join(', ') : 'No sound hardware is plugged in.'));
}

async function historyList() {
  const list = await call('history');
  return list.length ? el('ul.rows', {}, list.map((c) => el('li', {}, el('span', {}, c.label, el('small', {}, [c.by, agoText(c.ago)].filter(Boolean).join(', '))), el('button', { onclick: () => undoAction(c.id).run() }, 'Undo')))) : el('p.hint', {}, 'Nothing has been changed since the device started.');
}

async function backup() {
  saveFile('mc-420-backup-' + new Date().toISOString().slice(0, 10) + '.json', JSON.stringify(await call('backup.get'), null, 1));
}
async function restoreBackup() {
  const [picked] = await pickFile('.json,application/json');
  if (!picked) return;
  let saved = null;
  try { saved = JSON.parse(await picked.text()); } catch { toast('That file is not an MC-420 backup'); return; }
  if (!(await ask('Restore this backup?', 'It replaces every setting, controller map and layout. You can undo it.', 'Restore'))) return;
  await call('backup.set', saved);
  toast('Backup restored', undoAction());
}

export const SECTIONS = [
  { id: 'hardware', title: 'Audio hardware', words: 'audio setup hat interface card soundcard', build: audioSetups },
  { id: 'backup', title: 'Backup', words: 'backup restore export import save settings', build: async () => el('div.row', {}, el('button', { onclick: () => backup().catch(trouble) }, 'Download a backup'), el('button', { onclick: () => restoreBackup().catch(trouble) }, 'Restore a backup')) },
  { id: 'history', title: 'Recent changes', words: 'undo history changes', build: historyList },
  { id: 'power', title: 'Restart', words: 'restart reboot power sound', build: async () => el('div.row', {}, el('button', { onclick: () => restartSound().catch(trouble) }, 'Restart the sound'), el('button.danger', { onclick: async () => { if (await ask('Restart the device?', 'Loops are lost. Save your performance first.', 'Restart device', true)) call('device.reboot').then(() => toast('Restarting the device')).catch(trouble); } }, 'Restart the device')) },
];

export function setupView(wanted = '') {
  const search = el('input.search', { type: 'search', placeholder: 'Search settings and controls', ariaLabel: 'Search settings and controls', value: '' });
  const body = el('div'), banner = el('div.banner', { hidden: true }, el('span', {}, 'Some changes take effect when the sound restarts. Loops stay.'), el('button.main', { onclick: () => restartSound().catch(trouble) }, 'Restart sound'));
  const root = el('section.page.setup', {}, el('div.setup-head', {}, search, banner), body);
  let building = 0, expert = kept.get('expert', false);

  async function build() {
    const turn = ++building;
    if (!wire.paired) { body.replaceChildren(el('div.empty', {}, el('p', {}, 'Pair this browser to change settings.'), el('button.main', { onclick: () => document.dispatchEvent(new CustomEvent('needpair')) }, 'Pair this browser'))); return; }
    const [{ groups }, { values, stale }] = await Promise.all([loadSchema(), call('settings.get')]);
    if (turn !== building) return;
    banner.hidden = !stale;
    const text = search.value.trim().toLowerCase(), words = text.split(/\s+/).filter(Boolean);
    const fits = (...parts) => { const all = parts.join(' ').toLowerCase(); return words.every((w) => all.includes(w)); };
    const made = [];
    for (const g of groups) {
      if (g.needs === 'bluetooth' && !hasBluetooth()) continue;
      const items = g.items.filter((i) => (expert || words.length || !(g.expert || i.expert)) && fits(g.title, i.label, i.help, i.key));
      if (items.length) made.push(el('details.group', { open: words.length > 0 || kept.get('open.' + g.id, false) || wanted === g.id, ontoggle: (e) => kept.set('open.' + g.id, e.target.open) }, el('summary', {}, g.title), items.map((i) => settingRow(i, values[i.key] ?? {}, () => build().catch(trouble)))));
    }
    for (const s of SECTIONS) {
      if (!fits(s.title, s.words)) continue;
      const inside = el('div'), group = el('details.group', { open: kept.get('open.' + s.id, false) || wanted === s.id }, el('summary', {}, s.title), inside);
      const fill = () => s.build().then((n) => inside.replaceChildren(n)).catch((e) => inside.replaceChildren(el('p.hint', {}, e.message)));
      group.addEventListener('toggle', () => { kept.set('open.' + s.id, group.open); if (group.open) fill(); });
      if (group.open) fill();
      made.push(group);
    }
    if (words.length) {
      const found = CONTROLS.filter((c) => fits(c.group, c.label)).slice(0, 12);
      if (found.length) made.push(el('section.group.open', {}, el('h2', {}, 'Controls'), el('ul.rows', {}, found.map((c) => el('li', {}, el('span', {}, c.label, el('small', {}, c.group)), el('a.button', { href: '#mapping/' + c.id }, 'Map a controller to it'))))));
    }
    const nothing = made.length ? null : el('p.hint', {}, 'Nothing matches “' + search.value + '”.');
    body.replaceChildren(...made, nothing ?? el('label.setting-line', {}, el('span', {}, 'Show expert settings'), el('input.switch', { type: 'checkbox', role: 'switch', checked: expert, onchange: (e) => { expert = e.target.checked; kept.set('expert', expert); build().catch(trouble); } })));
    wanted = '';
  }
  const again = () => { if (!root.contains(document.activeElement) || document.activeElement.type !== 'range') build().catch(() => null); };
  search.addEventListener('input', () => build().catch(trouble));
  const stops = [on('access', again), on('settings', again), on('history', again)];
  build().catch(trouble);
  return { node: root, stop: () => stops.forEach((s) => s()) };
}
