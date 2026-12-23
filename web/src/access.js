import { call, wire, on, pair } from './wire.js';
import { frame } from './link.js';
import { pitchName } from './catalog.js';
import { el, sheet, toast, trouble, ask } from './dom.js';

const guessName = () => { const a = navigator.userAgent; return /iPhone/.test(a) ? 'iPhone' : /iPad/.test(a) ? 'iPad' : /Android/.test(a) ? 'Android phone' : /Mac/.test(a) ? 'Mac' : /Windows/.test(a) ? 'Windows laptop' : /Linux/.test(a) ? 'Linux laptop' : 'Browser'; };

let open = null;
export function pairSheet() {
  if (open || wire.paired) return;
  const body = el('div'), stops = [];
  const start = () => {
    const name = el('input', { type: 'text', value: guessName(), maxLength: 40, ariaLabel: 'Name for this browser' });
    body.replaceChildren(el('p', {}, 'Anyone on this Wi-Fi can watch. To play and change settings, approve this browser on the MC-420 itself.'), el('form', { onsubmit: (e) => {
      e.preventDefault();
      body.replaceChildren(el('p', {}, 'Asking the MC-420'));
      pair(name.value).then(() => { toast('This browser is paired'); open?.close(); }).catch((x) => { if (open) body.replaceChildren(el('p', {}, x.message.charAt(0).toUpperCase() + x.message.slice(1) + '.'), el('div.row.end', {}, el('button.main', { onclick: start }, 'Try again'))); });
    } }, el('label.stacked', {}, 'Name for this browser', name), el('div.row.end', {}, el('button.main', { type: 'submit' }, 'Pair'))));
  };
  stops.push(on('approve', ({ notes, seconds }) => {
    const left = el('span', {}, String(seconds)), timer = setInterval(() => { left.textContent = String(Math.max(0, +left.textContent - 1)); }, 1000);
    stops.push(() => clearInterval(timer));
    body.replaceChildren(el('p.approve', {}, 'Press the pad that blinks green'), el('p', {}, 'It is at the bottom right of the pad grid. On a keyboard without pads, play these three keys in order:'),
      el('p.approve-notes', {}, notes.map((n) => el('span', {}, pitchName(n)))), el('p.hint', {}, left, ' seconds left'));
  }));
  start();
  open = sheet('Pair this browser', () => body);
  open.addEventListener('close', () => { open = null; stops.forEach((s) => s()); if (!wire.paired && wire.open) call('pair.cancel').catch(() => null); });
}

const RADIO = ['', 'Off in Setup', 'No Bluetooth hardware answers', 'Starting', 'Ready', 'Looking for a known keyboard', 'Connected'];
const PAIRING = ['', 'Searching. Put the keyboard in pairing mode.', 'Connecting', 'Paired', 'That did not work. Put the keyboard in pairing mode and try again.', 'This keyboard asks for a passkey.'];

function bluetooth() {
  const state = el('p'), known = el('div'), others = el('div'), actions = el('div'), root = el('section', { hidden: true }, el('h2', {}, 'Bluetooth keyboards'), state, actions, others, known);
  let seen = '', offered = '', looking = null;
  const act = (p) => call('bluetooth', p).catch(trouble);
  const list = async () => {
    const all = await call('bluetooth.list');
    known.replaceChildren(all.length ? el('ul.rows', {}, all.map((k) => el('li', {}, el('span', {}, k.name || 'Keyboard', el('small', {}, k.connected ? 'Connected' : 'Not in range')), el('button.danger', { onclick: async () => { if (await ask('Forget ' + (k.name || 'this keyboard') + '?', 'You have to pair it again to use it.', 'Forget', true)) { await act({ do: 'forget', address: k.address, type: k.type }); setTimeout(() => list().catch(() => null), 1200); } } }, 'Forget')))) : el('p.hint', {}, 'No keyboard is paired yet.'));
  };
  const offer = async () => {
    const all = await call('bluetooth.nearby'), text = JSON.stringify(all);
    if (text === offered) return;
    offered = text;
    others.replaceChildren(all.length ? el('div', {}, el('p.hint', {}, 'Is your keyboard here? A keyboard that says it sends MIDI pairs by itself; choose any other one.'), el('ul.rows', {}, all.map((k) => el('li', {}, el('span', {}, k.name), el('button', { onclick: () => act({ do: 'choose', address: k.address, type: k.type }) }, 'Choose'))))) : '');
  };
  const stopLooking = () => { clearInterval(looking); looking = null; };
  const look = (pairing) => {
    const may = pairing === 1 || pairing === 4;
    if (may) offer().catch(() => null); else { offered = ''; others.replaceChildren(); }
    if (pairing === 1 && !looking) looking = setInterval(() => offer().catch(() => null), 2000);
    if (pairing !== 1) stopLooking();
  };
  const show = () => {
    const radio = frame.bleRadio(), pairing = frame.blePairing(), now = [radio, pairing, frame.bleLinks(), wire.paired].join();
    root.hidden = !frame.arrived || radio === 0 || !wire.paired;
    if (now === seen || root.hidden) return;
    seen = now;
    look(pairing);
    state.textContent = PAIRING[pairing] || RADIO[radio];
    const busy = pairing === 1 || pairing === 2 || pairing === 5;
    const digits = el('input', { type: 'text', inputMode: 'numeric', pattern: '[0-9]{6}', maxLength: 6, required: true, autocomplete: 'off', ariaLabel: 'Six-digit passkey', placeholder: 'Six digits' });
    actions.replaceChildren(pairing === 5 ? el('form.row', { onsubmit: (e) => { e.preventDefault(); act({ do: 'passkey', digits: digits.value }); } }, digits, el('button.main', { type: 'submit' }, 'Enter')) : '', busy ? el('button', { onclick: () => act({ do: 'cancel' }) }, 'Stop') : radio > 2 ? el('button', { onclick: () => act({ do: 'pair' }) }, 'Pair a keyboard') : '');
    list().catch(() => null);
  };
  return { node: root, show, stop: stopLooking };
}

const TOKEN_HINT = {
  device: 'This MC-420 made its own token. Programs that send MIDI to port 9401 over Wi-Fi need it.',
  owner: 'Programs that send MIDI to port 9401 over Wi-Fi need this token. It is set in aloop.conf.',
  off: 'The token is empty in aloop.conf, so no program can send MIDI over Wi-Fi.',
};

export function accessView() {
  const browsers = el('div'), ble = bluetooth();
  async function refresh() {
    if (!wire.paired) { browsers.replaceChildren(el('div.empty', {}, el('p', {}, 'This browser can watch. Pair it to play and change settings.'), el('button.main', { onclick: pairSheet }, 'Pair this browser'))); return; }
    const { browsers: all, remoteToken, remoteTokenSetBy } = await call('access.list'), secret = el('code', { hidden: true }, remoteToken);
    browsers.replaceChildren(el('ul.rows', {}, all.map((b) => el('li', {}, el('span', {}, b.name, b.me ? el('small', {}, 'This browser') : null), el('button.danger', { onclick: async () => { if (await ask('Remove ' + b.name + '?', 'It has to be approved on the MC-420 again before it can play or change anything.', 'Remove', true)) call('access.revoke', { id: b.id }).then(refresh).catch(trouble); } }, 'Remove')))),
      el('div.setting', {}, el('div.setting-text', {}, el('strong', {}, 'Remote MIDI token'), el('p', {}, TOKEN_HINT[remoteTokenSetBy]), secret),
        remoteToken ? el('button', { onclick: () => { secret.hidden = !secret.hidden; } }, 'Show or hide') : el('span.hint', {}, remoteTokenSetBy === 'off' ? 'Switched off' : 'Not ready'),
        remoteTokenSetBy === 'device' ? el('button', { onclick: newToken }, 'New token') : null));
  }
  async function newToken() {
    if (await ask('Make a new token?', 'The old one opens nothing any more. Programs need the new one the next time they connect.', 'New token', true)) call('access.token.new').then(({ kept }) => { if (!kept) toast('The new token works until power off: the card could not be written.'); return refresh(); }).catch(trouble);
  }
  const again = () => refresh().catch(trouble), stops = [ble.stop, on('access', () => { again(); ble.show(); }), on('frame', ble.show)];
  again();
  ble.show();
  return { node: el('section.page', {}, el('section', {}, el('h2', {}, 'Paired browsers'), browsers), ble.node), stop: () => stops.forEach((s) => s()) };
}
