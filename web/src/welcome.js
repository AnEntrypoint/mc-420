import { el } from './dom.js';

export async function welcome() {
  const box = el('main.welcome'), home = 'http://' + location.host + '/';
  document.body.replaceChildren(box);
  document.body.dataset.view = 'welcome';
  const after = () => box.replaceChildren(el('h1', {}, 'You’re connected'), el('p', {}, 'Open your browser and go to'), el('p.address', {}, location.host), el('p.hint', {}, 'Your phone keeps this Wi-Fi even though it has no internet.'), el('a.button.main', { href: home }, 'Open it here'));
  const first = () => box.replaceChildren(el('h1', {}, 'MC-420'), el('p', {}, 'See, play and set up the instrument from this phone or laptop.'), el('button.main', { onclick: async () => { await fetch('/captive/continue', { method: 'POST' }); after(); } }, 'Continue'));
  const { accepted } = await (await fetch('/captive/state')).json().catch(() => ({ accepted: false }));
  if (accepted) after(); else first();
}
