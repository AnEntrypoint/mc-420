const timesIn = (text, part) => part ? text.split(part).length - 1 : 0;
const spanOf = (text, edit) => {
  if (edit.byte !== undefined) return text.startsWith(edit.old, edit.byte) ? edit.byte : -1;
  if (edit.line === undefined) return timesIn(text, edit.old) === 1 ? text.indexOf(edit.old) : -1;
  const lines = text.split('\n'), begin = lines.slice(0, edit.line - 1).join('\n').length + (edit.line > 1 ? 1 : 0);
  return timesIn(lines[edit.line - 1] ?? '', edit.old) === 1 ? text.indexOf(edit.old, begin) : -1;
};
export function brokenText(text, edit) {
  const at = spanOf(text, edit);
  if (at < 0) throw new Error('"' + edit.old + '" does not stand exactly once in ' + edit.file);
  return text.slice(0, at) + edit.new + text.slice(at + edit.old.length);
}
export function placesAstray(plants, textOf) {
  const seen = new Set(), astray = [];
  for (const p of plants) {
    if (!p.rule || !p.check || !p.expect || !p.edits?.length) astray.push((p.rule ?? '?') + ': a plant needs rule, check, expect and edits');
    if (seen.has(p.rule)) astray.push(p.rule + ': the rule stands twice');
    seen.add(p.rule);
    for (const file of new Set((p.edits ?? []).map((e) => e.file))) {
      try { const text = textOf(file); if (p.edits.filter((e) => e.file === file).reduce(brokenText, text) === text) astray.push(p.rule + ': the plant changes nothing'); } catch (e) { astray.push(p.rule + ': ' + e.message); }
    }
  }
  return astray;
}
export const shareOf = (plants, share) => { const [mine, all] = share.split('/').map(Number), checks = [...new Set(plants.map((p) => p.check))]; return plants.filter((p) => checks.indexOf(p.check) % all === mine - 1); };
export function verdictOf(plant, made, played) {
  if (!made.ok) return { caught: false, why: 'the broken code does not build', said: made.text.slice(-3000) };
  if (/\*\*\*Skipped/.test(played.text)) return { caught: false, why: 'the check was skipped' };
  if (played.ok) return { caught: false, why: 'the check stays green' };
  const ending = /\*\*\*(Timeout|Exception[^\n]*|Not Run|Skipped)/.exec(played.text)?.[1];
  if (ending && !plant.endsBy) return { caught: false, why: 'it ended by ' + ending + ', not by its own words', said: played.text.slice(-3000) };
  if (!played.text.includes(plant.expect)) return { caught: false, why: 'red, but without "' + plant.expect + '"', said: played.text.split('\n').filter((l) => /FAIL|not ok|rror/.test(l)).slice(0, 30).join('\n') };
  return { caught: true };
}
const encoded = (s) => String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
export const junitOf = (results) => '<testsuite name="planted" tests="' + results.length + '" failures="' + results.filter((r) => !r.caught).length + '">' + results.map((r) => '<testcase name="' + encoded('planted: ' + r.rule) + '" classname="' + encoded(r.check) + '" status="' + (r.caught ? 'run' : 'fail') + '"><system-out>' + encoded((r.caught ? 'PASS' : 'FAIL') + ' planted for ' + r.rule + (r.caught ? '' : ': ' + r.why)) + '</system-out></testcase>').join('\n') + '</testsuite>\n';
