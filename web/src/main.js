import { connect, wire, on, wakeConnection } from './wire.js';
import { startClock, clock } from './clock.js';
import { startDrawing, frame, pace } from './link.js';
import { eachDraw, touch } from './surface.js';
import { beatRow } from './blocks.js';
import { playView, computerKeys } from './play.js';
import { statusView } from './status.js';
import { setupView } from './setup.js';
import { libraryView } from './library.js';
import { mappingView } from './mapping.js';
import { accessView, pairSheet } from './access.js';
import { welcome } from './welcome.js';
import { el, setFlag, setText } from './dom.js';

const VIEWS = { play: ['Play', playView], status: ['Status', statusView], library: ['Library', libraryView], mapping: ['Mapping', mappingView], access: ['Access', accessView], setup: ['Setup', setupView] };

function comingWord() {
  const bars = frame.buildBars();
  if (frame.coming('gathers') && frame.loopsToTurn()) return 'Let go: ' + (bars > 0 ? 'at the drop' : 'next bar');
  if (bars > 0) return 'Drop in ' + Math.ceil(bars);
  if (frame.coming('bar')) return 'Next bar';
  return frame.coming('lengths') ? '4, 8 or 16 bars' : '';
}

function app() {
  const strip = beatRow(), tempo = el('span.bar-tempo', {}, '–'), coming = el('span.bar-coming', { role: 'status', hidden: true }), notice = el('div.notice', { role: 'status', hidden: true });
  const pairButton = el('button.main.bar-pair', { hidden: true, onclick: pairSheet }, 'Pair');
  const links = Object.entries(VIEWS).map(([id, [label]]) => el('a', { href: '#' + id }, label));
  const stage = el('main');
  document.body.replaceChildren(el('header.bar', {}, strip.node, coming, tempo, pairButton), stage, el('nav', { ariaLabel: 'Pages' }, links), notice, el('div', { id: 'toast', role: 'status', hidden: true }));
  let live = null;

  const say = () => {
    const text = !wire.open ? 'Reconnecting to the MC-420' : !wire.online ? 'Waiting for the sound to start' : '';
    notice.hidden = !text;
    setText(notice, text);
    pairButton.hidden = !wire.open || wire.paired;
  };
  function route() {
    const [id, detail] = location.hash.slice(1).split('/'), view = VIEWS[id] ? id : 'play';
    live?.stop?.();
    document.body.dataset.view = view;
    links.forEach((a) => { if (a.hash === '#' + view) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current'); });
    live = VIEWS[view][1](detail);
    stage.replaceChildren(live.node);
    stage.scrollTop = 0;
  }
  addEventListener('hashchange', route);
  for (const event of ['open', 'closed', 'sound', 'access']) on(event, say);
  on('frame', () => setText(tempo, frame.flag('timeline') ? frame.bpm().toFixed(1) : '–'));
  on('frame', () => { if (!notice.hidden) say(); });
  on('frame', () => setFlag(document.body, 'loud', frame.flag('tooLoud')));
  on('frame', () => { const word = comingWord(); coming.hidden = !word; setText(coming, word); setFlag(coming, 'near', frame.buildBars() > 0 && frame.buildBars() <= 1); });
  eachDraw(strip.draw);
  document.addEventListener('needpair', pairSheet);
  document.addEventListener('visibilitychange', wakeConnection);
  addEventListener('pageshow', wakeConnection);
  addEventListener('keydown', (e) => { if (e.key === '/' && !e.target.closest?.('input, select, textarea')) { e.preventDefault(); location.hash = 'setup'; setTimeout(() => document.querySelector('.search')?.focus(), 0); } });
  let screenLock = null;
  const stayAwake = async () => { if (document.visibilityState === 'visible' && !screenLock && navigator.wakeLock) { screenLock = await navigator.wakeLock.request('screen').catch(() => null); screenLock?.addEventListener('release', () => { screenLock = null; }); } };
  document.addEventListener('pointerdown', stayAwake);
  route();
  computerKeys();
  startClock();
  connect();
  startDrawing();
  setTimeout(say, 800);
}

globalThis.mc420 = { wire, clock, frame, pace, touch };
if (location.pathname === '/welcome') welcome(); else app();
