import { execFileSync, spawnSync } from 'node:child_process';
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { brokenText, junitOf, placesAstray, shareOf, verdictOf } from './plants.mjs';

const repo = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const plants = JSON.parse(readFileSync(join(repo, 'tools/proofs/plants.json'), 'utf8'));
const astray = placesAstray(plants, (file) => existsSync(join(repo, file)) ? readFileSync(join(repo, file), 'utf8') : '');
if (process.argv[2] === 'look') {
  for (const one of astray) console.log('FAIL never tried: ' + one);
  console.log((astray.length ? 'FAIL ' : 'PASS ') + plants.length + ' plants stand where they say');
  process.exit(astray.length ? 1 : 0);
}
const [, , out, share = '1/1', only = ''] = process.argv;
if (!out) { console.error('usage: node tools/proofs/plant.mjs look | <folder for the results> [share/shares] [regular expression over the rules]'); process.exit(2); }

const tree = join(repo, 'build/plants/tree'), build = join(tree, 'build/host-tests/glibc');
rmSync(tree, { recursive: true, force: true });
for (const file of execFileSync('git', ['ls-files', '-z'], { cwd: repo, maxBuffer: 1 << 28 }).toString().split('\0').filter(Boolean)) if (existsSync(join(repo, file))) cpSync(join(repo, file), join(tree, file));
const run = (command, args, minutes = 20) => { const r = spawnSync(command, args, { cwd: tree, encoding: 'utf8', maxBuffer: 1 << 28, timeout: minutes * 60000 }); return { ok: r.status === 0, text: (r.stdout ?? '') + (r.stderr ?? '') }; };
const configured = run('cmake', ['-S', join(tree, 'test'), '-B', build, '-G', 'Ninja', '-DALOOP_TEST_LANE=glibc', '-DCMAKE_C_COMPILER_LAUNCHER=ccache', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache', '-DALOOP_TEST_TMPFS=' + join(repo, '.host-tests/usb'), '-DALOOP_TEST_VFAT=' + join(repo, '.host-tests/stick')]);
if (!configured.ok) { console.error(configured.text); process.exit(1); }

const known = new Set(run('ninja', ['-C', build, '-t', 'targets', 'all']).text.split('\n').map((l) => l.split(':')[0]));
const tests = new Map(JSON.parse(run('ctest', ['--test-dir', build, '--show-only=json-v1']).text.replace(/^[^{]*/, '')).tests.map((t) => [t.name, t]));
const property = (name, wanted) => [tests.get(name).properties?.find((p) => p.name === wanted)?.value ?? []].flat();
const withSetups = (name, seen = new Set()) => { if (seen.has(name)) return seen; seen.add(name); for (const needed of property(name, 'FIXTURES_REQUIRED')) for (const other of tests.keys()) if (property(other, 'FIXTURES_SETUP').includes(needed)) withSetups(other, seen); return seen; };
const targetsOf = (name) => [...new Set([...withSetups(name)].flatMap((one) => [...readFileSync(tests.get(one).command.at(-1), 'utf8').matchAll(/host-tests\/glibc\/([A-Za-z0-9_]+)/g)].map((m) => m[1]).filter((t) => known.has(t))))];
const builds = (targets) => targets.length ? run('ninja', ['-C', build, ...targets]) : { ok: true, text: '' };
const plays = (name) => run('ctest', ['--test-dir', build, '-R', '^' + name.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '$', '-V', '--no-tests=error', '--timeout', '900'], 25);

const chosen = shareOf(plants.filter((p) => new RegExp(only).test(p.rule)), share);
const whole = new Map(), results = [];
const say = (rule, verdict) => { console.log((verdict.caught ? 'PASS' : 'FAIL') + ' planted for ' + rule + (verdict.caught ? '' : ': ' + verdict.why)); if (verdict.said) console.log(verdict.said); };
const wholeRun = (name) => {
  if (!whole.has(name)) { const made = tests.has(name) ? builds(targetsOf(name)) : { ok: false, text: 'no such check' }; whole.set(name, made.ok ? plays(name) : { ok: false, text: made.text }); }
  return whole.get(name);
};
function tried(plant) {
  const unbroken = wholeRun(plant.check);
  if (/\*\*\*Skipped/.test(unbroken.text)) return { caught: false, why: 'the check was skipped here', said: unbroken.text.slice(-1500) };
  if (!unbroken.ok) return { caught: false, why: 'the check does not pass on the whole code', said: unbroken.text.slice(-3000) };
  const before = new Map(plant.edits.map((e) => [e.file, readFileSync(join(tree, e.file), 'utf8')]));
  try {
    for (const [file, text] of before) writeFileSync(join(tree, file), plant.edits.filter((e) => e.file === file).reduce(brokenText, text));
    const made = builds(targetsOf(plant.check));
    return verdictOf(plant, made, made.ok ? plays(plant.check) : null);
  } finally {
    for (const [file, text] of before) writeFileSync(join(tree, file), text);
  }
}
for (const plant of chosen) {
  const verdict = astray.some((a) => a.startsWith(plant.rule + ':')) ? { caught: false, why: 'never tried: its place in the code is gone' } : tried(plant);
  results.push({ rule: plant.rule, check: plant.check, ...verdict });
  say(plant.rule, verdict);
}
const first = chosen.find((p, i) => results[i].caught);
const blind = first ? tried({ ...first, edits: first.edits.map((e) => ({ ...e, new: e.old })) }) : { caught: true };
const honest = !blind.caught;
console.log((honest ? 'PASS' : 'FAIL') + ' a plant that changes nothing is not called caught');
mkdirSync(out, { recursive: true });
writeFileSync(join(out, 'planted-' + share.replace('/', '-of-') + '.junit.xml'), junitOf(honest ? results : results.map((r) => ({ ...r, caught: false, why: 'the runner called an empty change caught' }))));
process.exit(honest && results.every((r) => r.caught) ? 0 : 1);
