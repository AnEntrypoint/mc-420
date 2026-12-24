import { wire, call } from './wire.js';
import { el, setFlag, setText, trouble } from './dom.js';

const LOOK_MS = 250, TAKES_UP_MS = 150, REST_MS = 2000, LOST_MS = 3000;
const MOOD = { good: 'good', bad: 'bad' };
const titled = (text) => text.charAt(0).toUpperCase() + text.slice(1);
const amount = (value, unit) => (unit === 'us' ? (value / 1000).toFixed(2) + ' ms' : value.toLocaleString('en') + (unit ? ' ' + unit : ''));

export function counterShown({ name, value, unit, limit, since }) {
  const timed = unit !== '' && limit !== null;
  return { label: titled(name) + (since === 'minute' ? ', last minute' : ''), text: timed && unit === 'us' ? (value / 1000).toFixed(2) + ' of ' + amount(limit, unit) : amount(value, unit), mood: limit !== null && value > limit ? 'bad' : '' };
}

export function selfTestShown({ state, ask, parts }) {
  const running = state === 'running' || state === 'asks', whole = parts.length > 0 && !running && parts.every((p) => p.result === 'not tested' && p.found === parts[0].found);
  const at = running ? parts.findIndex((p) => p.found === 'not reached') : -1;
  return {
    running,
    ask: running ? ask || 'Testing: ' + (parts[at]?.name ?? '') : whole ? titled(parts[0].found) : '',
    answers: state !== 'asks' ? [] : ask.endsWith('?') ? [['Yes', true], ['No', false]] : [['Done', true]],
    start: running ? '' : parts.length ? 'Test again' : 'Start the self test',
    rows: whole ? [] : parts.map((p, i) => ({ label: titled(p.name), text: p.found === 'not reached' ? (i === at ? 'Now' : '–') : titled(p.found), mood: MOOD[p.result] ?? '' })),
  };
}

const rowsIn = (list) => {
  const rows = [];
  return (wanted) => {
    while (rows.length > wanted.length) rows.pop().node.remove();
    wanted.forEach((want, i) => {
      if (!rows[i]) { const name = el('dt'), value = el('dd'); rows[i] = { name, value, node: el('div.fact', {}, name, value) }; list.append(rows[i].node); }
      setText(rows[i].name, want.label);
      setText(rows[i].value, want.text);
      setFlag(rows[i].node, 'mood', want.mood);
    });
  };
};

export function deviceChecks() {
  const say = (method, p) => { if (!wire.paired) { document.dispatchEvent(new CustomEvent('needpair')); return; } call(method, p).then(() => setTimeout(() => { if (!over) call('selftest.get').then(show, trouble); }, TAKES_UP_MS), trouble); };
  const question = el('p.test-ask', { ariaLive: 'polite' }), answers = el('div.row'), stop = el('button', { onclick: () => say('selftest.stop') }, 'Stop'), start = el('button.main', { onclick: () => say('selftest.start') });
  const results = el('dl.test-parts'), counts = el('dl'), showRows = rowsIn(results), showCounts = rowsIn(counts);
  const test = el('section', { hidden: true }, el('h2', {}, 'Self test'), question, answers, el('div.row', {}, start, stop), results), counters = el('section', { hidden: true }, el('h2', {}, 'Counters since the start'), counts);
  let running = false, offered = '', over = false;

  function show(said) {
    const now = selfTestShown(said), offer = JSON.stringify(now.answers);
    running = now.running;
    test.hidden = false;
    question.hidden = !now.ask;
    setText(question, now.ask);
    if (offer !== offered) { offered = offer; answers.replaceChildren(...now.answers.map(([label, heard]) => el('button.main', { onclick: () => say('selftest.answer', { heard }) }, label))); }
    answers.hidden = !now.answers.length;
    start.hidden = running;
    setText(start, now.start);
    stop.hidden = !running;
    showRows(now.rows);
  }
  const repeating = (method, take, pause, lost = () => null) => {
    let timer = 0;
    const once = async () => {
      let given = 0;
      const tooLong = new Promise((_, fail) => { given = setTimeout(() => fail(new Error('no answer')), LOST_MS); });
      try { if (document.visibilityState === 'visible') take(await Promise.race([call(method), tooLong])); } catch { lost(); }
      clearTimeout(given);
      if (!over) timer = setTimeout(once, pause());
    };
    once();
    return () => clearTimeout(timer);
  };
  const stops = [
    repeating('selftest.get', show, () => (running ? LOOK_MS : REST_MS), () => { running = false; test.hidden = true; }),
    repeating('counters.get', ({ counters: all }) => { counters.hidden = !all.length; showCounts(all.map(counterShown)); }, () => REST_MS, () => { counters.hidden = true; }),
  ];
  return { nodes: [test, counters], stop: () => { over = true; stops.forEach((end) => end()); } };
}
