import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { plants } from './functions.mjs';
import { resultsOf } from './sheet-of.mjs';
import { standingResults } from './standing.mjs';

const DAYS_A_RESULT_STANDS = 3;
const [out] = process.argv.slice(2), repository = process.env.GITHUB_REPOSITORY;
if (!out || !repository) { console.error('usage: GITHUB_REPOSITORY=<owner/name> node tools/proofs/fetch-planted.mjs <planted.json>'); process.exit(2); }
const said = (command, ...args) => execFileSync(command, args, { encoding: 'utf8', maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'pipe'] });
const tried = (work, otherwise) => { try { return work(); } catch (e) { console.log(String(e.stderr || e.message).trim().split('\n')[0]); return otherwise; } };
const treeAt = (commit) => ({ cmake: said('git', 'show', commit + ':test/CMakeLists.txt'), treeOf: (path) => { try { return said('git', 'rev-parse', '--verify', '--quiet', commit + ':' + path).trim(); } catch { return 'none'; } } });

const since = new Date(Date.now() - DAYS_A_RESULT_STANDS * 86400000).toISOString().slice(0, 10);
const { workflow_runs: listed } = JSON.parse(said('gh', 'api', 'repos/' + repository + '/actions/workflows/planted.yml/runs?branch=main&status=completed&per_page=20&created=%3E%3D' + since));
const runs = listed.flatMap((run) => tried(() => {
  const folder = mkdtempSync(join(tmpdir(), 'planted-'));
  said('gh', 'run', 'download', String(run.id), '--repo', repository, '--pattern', 'planted-*', '--dir', folder);
  const results = readdirSync(folder, { recursive: true }).filter((f) => f.endsWith('junit.xml')).flatMap((f) => resultsOf(readFileSync(join(folder, f), 'utf8')));
  said('git', 'fetch', '--quiet', '--depth', '1', 'origin', run.head_sha);
  return [{ commit: run.head_sha, results, at: treeAt(run.head_sha), plants: JSON.parse(said('git', 'show', run.head_sha + ':tools/proofs/plants.json')) }];
}, []));
const standing = standingResults(plants, treeAt('HEAD'), runs);
if (!existsSync(dirname(out))) mkdirSync(dirname(out), { recursive: true });
writeFileSync(out, JSON.stringify(standing));
console.log(standing.length + ' of ' + plants.length + ' planted faults have a result that still stands, from ' + runs.length + ' runs');
for (const plant of plants) { const own = standing.find((r) => r.name === 'planted: ' + plant.rule); console.log((own ? own.result + ' at ' + own.commit.slice(0, 8) : 'to be tried again') + ': ' + plant.rule); }
