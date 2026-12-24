import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { labCounts, labOf } from '../../docs/proofs/lab.mjs';
import { functions } from './functions.mjs';
import { emptyHistory, faultsOf, remember } from '../../docs/proofs/sheet.mjs';

const [out, site] = process.argv.slice(2), repository = process.env.GITHUB_REPOSITORY;
if (!out || !site || !repository) { console.error('usage: GITHUB_REPOSITORY=<owner/name> node tools/proofs/collect.mjs <site folder> <address of the published site>'); process.exit(2); }
const gh = (...args) => execFileSync('gh', args, { encoding: 'utf8', maxBuffer: 1 << 26 });

async function published(name) {
  const reply = await fetch(site.replace(/\/$/, '') + '/proofs/' + name + '?' + Date.now());
  if (reply.status === 404) return null;
  if (!reply.ok) throw new Error(name + ' on the published site answers ' + reply.status + ', and the history must not be lost');
  return reply.json();
}
const ofThisRepository = (a) => !a.expired && a.workflow_run.head_branch === 'main' && a.workflow_run.head_repository_id === a.workflow_run.repository_id;

let history = await published('history.json') ?? emptyHistory(), newest = await published('proofs.json');
const seen = new Set(history.runs.map((r) => r.run.split('/').at(-1)));
const waiting = JSON.parse(gh('api', 'repos/' + repository + '/actions/artifacts?name=proofs&per_page=100')).artifacts.filter(ofThisRepository).filter((a) => !seen.has(String(a.workflow_run.id))).sort((a, b) => a.created_at.localeCompare(b.created_at));
for (const artifact of waiting) {
  const folder = mkdtempSync(join(tmpdir(), 'proof-'));
  gh('run', 'download', String(artifact.workflow_run.id), '--repo', repository, '--name', 'proofs', '--dir', folder);
  const sheet = JSON.parse(readFileSync(join(folder, 'proofs.json'), 'utf8')), wrong = faultsOf(sheet);
  if (sheet.run?.split('/').at(-1) !== String(artifact.workflow_run.id)) wrong.push('it names another run than ' + artifact.workflow_run.id);
  if (wrong.length) throw new Error('the sheet of run ' + artifact.workflow_run.id + ': ' + wrong.slice(0, 5).join('; '));
  history = remember(history, sheet);
  if (!newest || sheet.made >= newest.made) newest = sheet;
}
mkdirSync(join(out, 'proofs'), { recursive: true });
if (newest) writeFileSync(join(out, 'proofs', 'proofs.json'), JSON.stringify(newest));
writeFileSync(join(out, 'proofs', 'history.json'), JSON.stringify(history));
const nights = new URL('../../docs/proofs/lab/', import.meta.url);
const lab = labOf(existsSync(nights) ? readdirSync(nights).filter((name) => name.endsWith('.jsonl')).sort().map((name) => readFileSync(new URL(name, nights), 'utf8')) : [], functions.map((f) => f.id));
if (lab.nights || lab.refusedCount) writeFileSync(join(out, 'proofs', 'lab.json'), JSON.stringify(lab));
console.log(lab.nights + ' nights on the lab MC-420, ' + JSON.stringify(labCounts(lab)) + ', ' + lab.refusedCount + ' lines refused' + lab.refused.map((why) => '\n  ' + why).join(''));
console.log(waiting.length + ' new sheets, ' + history.runs.length + ' runs in the history');
