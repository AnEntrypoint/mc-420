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
  if (fault === '-') return 'none';
  if (fault === 'itself' || fault.startsWith('itself:')) {
    const only = fault.slice('itself:'.length), planted = [...(own?.output ?? '').matchAll(PLANTED)].filter(([, , rule]) => !only || rule === only);
    return planted.length === 0 ? 'none' : planted.every(([, said]) => said === 'PASS') ? 'caught' : 'missed';
  }
  return { passed: 'caught', failed: 'missed' }[found.get(fault)?.result] ?? 'none';
}

function verdictOf(checks) {
  const failed = checks.filter((c) => c.result === 'failed'), missed = checks.filter((c) => c.fault === 'missed'), silent = checks.filter((c) => c.result !== 'passed' && c.result !== 'failed');
  const played = checks.length > 0 && !failed.length && !silent.length;
  if (failed.length) return { state: 'wrong', played, why: 'failed: ' + failed.map((c) => c.name).join('; ') };
  if (!checks.length) return { state: 'unknown', played, why: 'no check yet' };
  if (silent.length) return { state: 'unknown', played, why: 'did not run: ' + silent.map((c) => c.name).join('; ') };
  if (missed.length) return { state: 'unknown', played, why: 'a planted fault went unseen: ' + missed.map((c) => c.name).join('; ') };
  if (!checks.some((c) => c.fault === 'caught')) return { state: 'unknown', played, why: 'works in its check, no planted fault yet' };
  return { state: 'proven', played };
}

export function sheetOf({ functions, coverage, results, commit, run, made, packages, note }) {
  const found = new Map();
  for (const one of results) if (found.get(one.name)?.result !== 'failed') found.set(one.name, one);
  const astray = coverage.filter((c) => !functions.some((f) => covers(c.covers, f.id)) || !c.check || !c.fault);
  if (astray.length) throw new Error('tools/proofs/checks.tsv names no function, no check or no fault: ' + astray.map((c) => c.covers).join(', '));
  return { instrument: 'MC-420', note, commit, run, made, packages, functions: functions.map((fn) => {
    const checks = coverage.filter((c) => covers(c.covers, fn.id)).map((c) => { const own = found.get(c.check); return { name: c.check, result: own?.result ?? 'not run', fault: faultOf(c.fault, own, found), at: made }; });
    return { ...fn, ...verdictOf(checks), checks };
  }) };
}
