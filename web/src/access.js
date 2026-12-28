import { call, wire, on, pair } from './wire.js';
import { frame } from './link.js';
import { pitchName } from './catalog.js';
import { el, sheet, toast, trouble, ask } from './dom.js';
import { sealedFor } from './sealed.js';

const guessName = () => { const a = navigator.userAgent; return /iPhone/.test(a) ? 'iPhone' : /iPad/.test(a) ? 'iPad' : /Android/.test(a) ? 'Android phone' : /Mac/.test(a) ? 'Mac' : /Windows/.test(a) ? 'Windows laptop' : /Linux/.test(a) ? 'Linux laptop' : 'Browser'; };

const sentence = (e) => e.message.charAt(0).toUpperCase() + e.message.slice(1) + '.';

function showApproval(body, stops) {
  stops.push(on('approve', ({ notes, seconds }) => {
    const left = el('span', {}, String(seconds)), timer = setInterval(() => { left.textContent = String(Math.max(0, +left.textContent - 1)); }, 1000);
    stops.push(() => clearInterval(timer));
    body.replaceChildren(el('p.approve', {}, 'Hold the pad that blinks green, then let go'), el('p', {}, 'Hold it alone for three seconds, until it stops blinking. It is at the bottom right of the pad grid. On a keyboard without pads, hold these three keys together for three seconds:'),
      el('p.approve-notes', {}, notes.map((n) => el('span', {}, pitchName(n)))), el('p.hint', {}, left, ' seconds left'));
  }));
}

let open = null;
export function pairSheet() {
  if (open || wire.paired) return;
  const body = el('div'), stops = [];
  const start = () => {
    const name = el('input', { type: 'text', value: guessName(), maxLength: 40, ariaLabel: 'Name for this browser' });
    body.replaceChildren(el('p', {}, 'Anyone on this Wi-Fi can watch. To play and change settings, approve this browser on the MC-420 itself.'), el('form', { onsubmit: (e) => {
      e.preventDefault();
      body.replaceChildren(el('p', {}, 'Asking the MC-420'));
      pair(name.value).then(() => { toast('This browser is paired'); open?.close(); }).catch((x) => { if (open) body.replaceChildren(el('p', {}, sentence(x)), el('div.row.end', {}, el('button.main', { onclick: start }, 'Try again'))); });
    } }, el('label.stacked', {}, 'Name for this browser', name), el('div.row.end', {}, el('button.main', { type: 'submit' }, 'Pair'))));
  };
  showApproval(body, stops);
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

const FEWEST_PASSWORD_CHARS = 8;

function resetSheet() {
  const body = el('div'), stops = [];
  let waiting = false;
  const start = () => {
    waiting = true;
    body.replaceChildren(el('p', {}, 'Asking the MC-420'));
    call('password.reset').then(() => { waiting = false; toast('The password is mc420 again'); dialog.close(); }).catch((e) => { waiting = false; body.replaceChildren(el('p', { role: 'alert' }, sentence(e)), el('div.row.end', {}, el('button.main', { onclick: start }, 'Try again'))); });
  };
  showApproval(body, stops);
  body.append(el('p', {}, 'This sets the password to mc420 again. Loops, saved sets and settings stay. You approve it on the MC-420 itself, with its own pads or keys.'), el('div.row.end', {}, el('button.main', { onclick: start }, 'Set it to mc420')));
  const dialog = sheet('Forgot the password', () => body);
  dialog.addEventListener('close', () => { stops.forEach((s) => s()); if (waiting && wire.open) call('pair.cancel').catch(() => null); });
}

function passwordSheet({ isDefault, lasts }) {
  const field = (label, autocomplete) => { const input = el('input', { type: 'password', autocomplete, required: true, maxLength: 128, autocapitalize: 'off', spellcheck: false }); return { input, row: el('label.stacked', {}, label, input) }; };
  const current = field('Current password', 'current-password'), next = field('New password, at least 8 characters', 'new-password'), again = field('New password again', 'new-password');
  const problem = el('p.problem', { role: 'alert', hidden: true }), save = el('button.main', { type: 'submit' }, 'Change password');
  const show = el('input.switch', { type: 'checkbox', onchange: () => {
    for (const f of [current, next, again]) f.input.type = show.checked ? 'text' : 'password';
    again.row.hidden = show.checked;
    again.input.required = !show.checked;
  } });
  const say = (text) => { problem.textContent = text; problem.hidden = !text; };
  const dialog = sheet('Change the password', () => el('form', { onsubmit: async (e) => {
    e.preventDefault();
    if ([...next.input.value].length < FEWEST_PASSWORD_CHARS) return say('The new password needs at least 8 characters.');
    if (!show.checked && next.input.value !== again.input.value) return say('The two new passwords are not the same.');
    say('');
    save.disabled = true;
    try {
      const { key } = await call('password.begin');
      await call('password.set', sealedFor(key, current.input.value + '\n' + next.input.value));
      dialog.close();
      toast(lasts ? 'The password is changed' : 'The password is changed until the MC-420 is switched off');
    } catch (x) { say(sentence(x)); }
    save.disabled = false;
  } }, isDefault ? el('p', {}, 'The current password is mc420, as on every new MC-420.') : null, lasts ? null : el('p', {}, 'This MC-420 has no storage of its own. The change lasts until it is switched off, then the password is mc420 again.'),
    el('p.hint', {}, 'Somebody who only listens on the open Wi-Fi cannot read what you type here. Somebody who puts a device of their own between your phone and the MC-420 could. To rule that out, open this page over the network cable and change the password there.'),
    current.row, next.row, again.row, el('label.setting-line', {}, 'Show the passwords', show), problem, el('div.row.end', {}, save)));
}

function passwordRow(password) {
  const change = el('button', { onclick: () => passwordSheet(password) }, 'Change password');
  return el('div', {}, el('div.setting', {}, el('div.setting-text', {}, el('strong', {}, 'Password'), el('p', {}, 'For whoever manages this MC-420: it is asked for here before a change, and for the login as root over the network cable. Over Wi-Fi nobody can log in with it.'),
      password.lasts ? null : el('p', {}, 'This MC-420 has no storage of its own, so a new password lasts until it is switched off.')), change, password.isDefault ? null : el('button', { onclick: resetSheet }, 'Forgot it')), password.isDefault ? el('div.banner', {}, el('span', {}, 'This MC-420 still has the password it came with: mc420. Choose your own.')) : null);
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
    const { browsers: all, remoteToken, remoteTokenSetBy, password } = await call('access.list'), secret = el('code', { hidden: true }, remoteToken);
    browsers.replaceChildren(el('ul.rows', {}, all.map((b) => el('li', {}, el('span', {}, b.name, b.me ? el('small', {}, 'This browser') : null), el('button.danger', { onclick: async () => { if (await ask('Remove ' + b.name + '?', 'It has to be approved on the MC-420 again before it can play or change anything.', 'Remove', true)) call('access.revoke', { id: b.id }).then(refresh).catch(trouble); } }, 'Remove')))),
      el('div.setting', {}, el('div.setting-text', {}, el('strong', {}, 'Remote MIDI token'), el('p', {}, TOKEN_HINT[remoteTokenSetBy]), secret),
        remoteToken ? el('button', { onclick: () => { secret.hidden = !secret.hidden; } }, 'Show or hide') : el('span.hint', {}, remoteTokenSetBy === 'off' ? 'Switched off' : 'Not ready'),
        remoteTokenSetBy === 'device' ? el('button', { onclick: newToken }, 'New token') : null), passwordRow(password));
  }
  async function newToken() {
    if (await ask('Make a new token?', 'The old one opens nothing any more. Programs need the new one the next time they connect.', 'New token', true)) call('access.token.new').then(({ kept }) => { if (!kept) toast('The new token works until power off: the card could not be written.'); return refresh(); }).catch(trouble);
  }
  const again = () => refresh().catch(trouble), stops = [ble.stop, on('access', () => { again(); ble.show(); }), on('frame', ble.show)];
  again();
  ble.show();
  return { node: el('section.page', {}, el('section', {}, el('h2', {}, 'Paired browsers'), browsers), ble.node), stop: () => stops.forEach((s) => s()) };
}
