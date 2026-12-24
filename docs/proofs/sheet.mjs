export const LETTER = { proven: 'p', wrong: 'w', unknown: 'u', off: 'o' };
export const STATE_OF = { p: 'proven', w: 'wrong', u: 'unknown', o: 'off', '-': 'absent' };
const ORDER = ['wrong', 'unknown', 'off', 'proven'];
const RUNS_KEPT = 400;

const backs = (check) => check.result === 'passed' && check.fault === 'caught';
export function judge(fn) {
  const checks = fn.checks ?? [], failed = checks.filter((c) => c.result === 'failed');
  if (fn.off) return { state: 'off', why: fn.why ?? '' };
  if (failed.length) return { state: 'wrong', why: fn.why ?? 'failed: ' + failed.map((c) => c.name).join('; ') };
  if (fn.state === 'wrong') return { state: 'wrong', why: fn.why ?? '' };
  if (fn.state !== 'proven') return { state: 'unknown', why: fn.why ?? '' };
  const missed = checks.filter((c) => c.fault === 'missed');
  if (missed.length) return { state: 'unknown', why: 'a planted fault went unseen: ' + missed.map((c) => c.name).join('; ') };
  const open = checks.filter((c) => c.result === 'not known');
  if (open.length) return { state: 'unknown', why: 'no verdict from: ' + open.map((c) => c.name).join('; ') };
  if (!checks.some(backs)) return { state: 'unknown', why: 'called proven without a check that catches its planted fault' };
  return { state: 'proven', why: '' };
}

export const lastRunOf = (fn) => (fn.checks ?? []).filter((c) => c.result !== 'not run' && c.at).map((c) => c.at).sort().at(-1) ?? null;

export function rowsOf(sheet, history) {
  const known = new Set(sheet.functions.map((f) => f.id)), at = history.runs.findIndex((r) => r.run === sheet.run), before = at < 0 ? history.runs.length : at;
  const trail = (id) => (history.functions[id] ?? '').padStart(before, '-').slice(0, before);
  const rows = sheet.functions.map((fn) => {
    const verdict = judge(fn), past = trail(fn.id).replaceAll('-', ''), wasProven = past.endsWith('p');
    return { id: fn.id, group: fn.group, name: fn.name, ...verdict, broke: wasProven && (verdict.state === 'wrong' || verdict.state === 'unknown'), checks: fn.checks ?? [], lastRun: lastRunOf(fn), trail: trail(fn.id) + LETTER[verdict.state] };
  });
  for (const id of Object.keys(history.functions)) {
    const past = trail(id);
    if (!known.has(id) && /[^-]$/.test(past)) rows.push({ id, group: '', name: id, state: 'unknown', why: 'in the last sheet, missing from this one', broke: past.endsWith('p'), checks: [], lastRun: null, trail: past + '-' });
  }
  return rows.sort((a, b) => ORDER.indexOf(a.state) - ORDER.indexOf(b.state) || b.broke - a.broke || a.group.localeCompare(b.group) || a.name.localeCompare(b.name));
}

export function countsOf(rows) {
  const counts = { wrong: 0, unknown: 0, off: 0, proven: 0 };
  for (const row of rows) counts[row.state]++;
  return counts;
}
export const mayBeGiven = (rows) => rows.length > 0 && rows.every((r) => r.state === 'proven' || r.state === 'off');

export const emptyHistory = () => ({ runs: [], functions: {} });
export function remember(history, sheet) {
  if (history.runs.some((r) => r.run === sheet.run)) return history;
  const length = history.runs.length, functions = {}, letters = new Map(sheet.functions.map((fn) => [fn.id, LETTER[judge(fn).state]]));
  for (const id of new Set([...Object.keys(history.functions), ...letters.keys()])) functions[id] = ((history.functions[id] ?? '').padStart(length, '-') + (letters.get(id) ?? '-')).slice(-RUNS_KEPT);
  return { runs: [...history.runs, { commit: sheet.commit, run: sheet.run, made: sheet.made }].slice(-RUNS_KEPT), functions };
}

const RESULTS = ['passed', 'failed', 'not run', 'not known'], FAULTS = ['caught', 'missed', 'none'];
export function faultsOf(sheet) {
  const wrong = [];
  for (const key of ['instrument', 'commit', 'run', 'made']) if (typeof sheet[key] !== 'string' || !sheet[key]) wrong.push('no ' + key);
  if (!Array.isArray(sheet.functions) || !sheet.functions.length) return [...wrong, 'no functions'];
  if (sheet.note !== undefined && typeof sheet.note !== 'string') wrong.push('a note that is no text');
  const ids = new Set();
  for (const fn of sheet.functions) {
    if (!fn.id || !fn.group || !fn.name) wrong.push('a function without id, group or name: ' + JSON.stringify(fn).slice(0, 80));
    if (ids.has(fn.id)) wrong.push('twice: ' + fn.id);
    ids.add(fn.id);
    if (!(fn.state in LETTER)) wrong.push(fn.id + ' has the state ' + fn.state);
    for (const c of fn.checks ?? []) if (!c.name || !RESULTS.includes(c.result) || !FAULTS.includes(c.fault)) wrong.push(fn.id + ' has a check that says ' + JSON.stringify(c).slice(0, 80));
  }
  return wrong;
}
