import { covers } from './functions.mjs';

const decode = (s) => s.replace(/&(lt|gt|quot|apos|#\d+|amp);/g, (_, n) => ({ lt: '<', gt: '>', quot: '"', apos: "'", amp: '&' })[n] ?? String.fromCharCode(Number(n.slice(1))));
const attribute = (head, name) => decode(new RegExp('\\b' + name + '="([^"]*)"').exec(head)?.[1] ?? '');
export function resultsOf(xml) {
  return [...xml.matchAll(/<testcase\b([^>]*)>([\s\S]*?)<\/testcase>/g)].map(([, head, body]) => ({
    name: attribute(head, 'name'),
    result: { run: 'passed', fail: 'failed' }[attribute(head, 'status')] ?? 'not run',
    output: decode(/<system-out>([\s\S]*?)<\/system-out>/.exec(body)?.[1] ?? ''),
  }));
}

const PLANTED = /^\s*(PASS|FAIL) planted for (.+?)\s*$/gm;
function faultOf(fault, own, found) {
  if (fault.startsWith('itself:')) {
    const planted = [...(own?.output ?? '').matchAll(PLANTED)].filter(([, , rule]) => rule === fault.slice('itself:'.length));
    return planted.length === 0 ? 'none' : planted.every(([, said]) => said === 'PASS') ? 'caught' : 'missed';
  }
  return { passed: 'caught', failed: 'missed' }[found.get(fault)?.result] ?? 'none';
}

function faultsTogether(line, own, found, plants) {
  const planted = plants.filter((p) => p.id === line.covers && p.check === line.check).map((p) => 'planted: ' + p.rule);
  const all = [...(line.fault === '-' ? [] : [line.fault]), ...planted].map((fault) => faultOf(fault, own, found));
  return all.includes('missed') ? 'missed' : !all.length || all.includes('none') ? 'none' : 'caught';
}

function verdictOf(checks) {
  const failed = checks.filter((c) => c.result === 'failed'), missed = checks.filter((c) => c.fault === 'missed'), silent = checks.filter((c) => c.result !== 'passed' && c.result !== 'failed');
  const played = checks.length > 0 && !failed.length && !silent.length;
  if (failed.length) return { state: 'wrong', played, why: 'failed: ' + failed.map((c) => c.name).join('; ') };
  if (!checks.length) return { state: 'unknown', played, why: 'no check yet' };
  if (silent.length) return { state: 'unknown', played, why: 'did not run: ' + silent.map((c) => c.name).join('; ') };
  if (missed.length) return { state: 'unknown', played, why: 'a planted fault went unseen: ' + missed.map((c) => c.name).join('; ') };
  const untested = checks.filter((c) => c.fault !== 'caught');
  if (untested.length) return { state: 'unknown', played, why: 'works, no planted fault yet in: ' + untested.map((c) => c.name).join('; ') };
  return { state: 'proven', played };
}

const WEIGHT = { 'not run': 0, passed: 1, failed: 2 };
export function sheetOf({ functions, coverage, plants = [], results, commit, run, made, packages, note }) {
  const found = new Map();
  for (const one of results) if (!(WEIGHT[found.get(one.name)?.result] >= WEIGHT[one.result])) found.set(one.name, one);
  const astray = coverage.filter((c) => !functions.some((f) => covers(c.covers, f.id)) || !c.check || !c.fault || /^itself:?\s*$/.test(c.fault));
  if (astray.length) throw new Error('tools/proofs/checks.tsv names no function, no check, no fault or no rule after "itself:" in: ' + astray.map((c) => c.covers).join(', '));
  return { instrument: 'MC-420', note, commit, run, made, packages, functions: functions.map((fn) => {
    const checks = coverage.filter((c) => covers(c.covers, fn.id)).map((c) => { const own = found.get(c.check); return { name: c.check, result: own?.result ?? 'not run', fault: faultsTogether(c, own, found, plants), at: made }; });
    return { ...fn, ...verdictOf(checks), checks };
  }) };
}
