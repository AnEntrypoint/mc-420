export const LAB_LETTER = { proven: 'p', right: 'r', unknown: 'u', wrong: 'w' };
export const LAB_STATE_OF = { p: 'proven', r: 'right', u: 'unknown', w: 'wrong', '-': 'absent' };
const VERDICTS = ['proven', 'not known', 'wrong'], RESULTS = ['passed', 'failed', 'not run', 'not known'], FAULTS = ['caught', 'missed', 'none'];
const WORST_FIRST = ['wrong', 'unknown', 'right', 'proven'];
const NIGHTS_SHOWN = 30, REFUSED_SHOWN = 20;
const isTime = (at) => typeof at === 'string' && /^\d{4}-\d\d-\d\dT[\d:.]+Z$/.test(at) && !Number.isNaN(Date.parse(at));
const isName = (text) => typeof text === 'string' && /^[\w.+-]{4,80}$/.test(text);
const isRun = (text) => isName(text) || (typeof text === 'string' && /^https:\/\/github\.com\/[\w./-]{1,160}$/.test(text));
const isCheck = (c) => typeof c?.name === 'string' && c.name !== '' && RESULTS.includes(c.result) && FAULTS.includes(c.fault);

function wrongWith(line, ids) {
  if (!line || typeof line !== 'object') return 'no line of the bench';
  if (!ids.has(line.function)) return 'no such function: ' + String(line.function).slice(0, 60);
  if (!VERDICTS.includes(line.verdict)) return 'no such verdict: ' + String(line.verdict).slice(0, 60);
  if (!isName(line.build)) return 'no build';
  if (!isTime(line.at)) return 'no time in UTC';
  if (!isRun(line.run)) return 'no name of a run';
  if (line.checks !== undefined && !(Array.isArray(line.checks) && line.checks.every(isCheck))) return 'a check without name, result or fault';
  return '';
}

export function labStateOf({ verdict, checks = [] }) {
  if (verdict === 'wrong' || checks.some((c) => c.result === 'failed')) return 'wrong';
  if (verdict !== 'proven' || checks.some((c) => c.result !== 'passed')) return 'unknown';
  return checks.length && checks.every((c) => c.fault === 'caught') ? 'proven' : 'right';
}

export function labOf(texts, known) {
  const ids = new Set(known), refused = [], nights = new Map();
  for (const text of texts) for (const row of text.split('\n').filter((r) => r.trim())) {
    let line = null;
    try { line = JSON.parse(row); } catch { line = null; }
    const wrong = wrongWith(line, ids);
    if (wrong) { refused.push(wrong); continue; }
    const night = nights.get(line.run) ?? { run: line.run, build: line.build, at: line.at, played: new Map() }, own = { state: labStateOf(line), at: line.at, build: line.build, run: line.run, checks: (line.checks ?? []).map(({ name, result, fault }) => ({ name, result, fault })) }, before = night.played.get(line.function);
    if (line.at > night.at) night.at = line.at;
    if (!before || WORST_FIRST.indexOf(own.state) < WORST_FIRST.indexOf(before.state)) night.played.set(line.function, own);
    nights.set(line.run, night);
  }
  const inOrder = [...nights.values()].sort((a, b) => a.at.localeCompare(b.at)), shown = inOrder.slice(-NIGHTS_SHOWN), functions = {};
  for (const id of ids) {
    const last = inOrder.findLast((n) => n.played.has(id))?.played.get(id);
    if (last) functions[id] = { ...last, trail: shown.map((n) => LAB_LETTER[n.played.get(id)?.state] ?? '-').join('') };
  }
  const newest = inOrder.at(-1);
  return { nights: inOrder.length, newest: newest ? { run: newest.run, build: newest.build, at: newest.at } : null, functions, refused: refused.slice(0, REFUSED_SHOWN), refusedCount: refused.length };
}

export function labCounts(lab) {
  const counts = { wrong: 0, unknown: 0, right: 0, proven: 0 };
  for (const own of Object.values(lab?.functions ?? {})) counts[own.state]++;
  return counts;
}
