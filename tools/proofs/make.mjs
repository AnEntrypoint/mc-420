import { existsSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { countsOf, emptyHistory, faultsOf, rowsOf } from '../../docs/proofs/sheet.mjs';
import { coverage, functions, plants } from './functions.mjs';
import { resultsOf, sheetOf } from './sheet-of.mjs';

const [from, out] = process.argv.slice(2), { GITHUB_SHA: commit, GITHUB_RUN_ID, GITHUB_REPOSITORY, GITHUB_SERVER_URL } = process.env;
if (!from || !out || !commit || !GITHUB_RUN_ID) { console.error('usage, inside a workflow: node tools/proofs/make.mjs <folder with the artifacts> <proofs.json>'); process.exit(2); }
const files = existsSync(from) ? readdirSync(from, { recursive: true }).map((name) => join(from, name)) : [];
const results = files.filter((f) => f.endsWith('junit.xml')).flatMap((f) => resultsOf(readFileSync(f, 'utf8')));
for (const f of files.filter((name) => name.endsWith('planted.json'))) results.push(...JSON.parse(readFileSync(f, 'utf8')));
const build = files.find((f) => f.endsWith('aloop.build')), sha256 = build && JSON.parse(readFileSync(build, 'utf8')).aloop_sha256;
const sheet = sheetOf({ functions, coverage, plants, results, commit, run: [GITHUB_SERVER_URL, GITHUB_REPOSITORY, 'actions/runs', GITHUB_RUN_ID].join('/'), made: new Date().toISOString(), packages: sha256 ? [{ name: 'aloop, the program in every image', sha256 }] : [], note: 'Checked on computers, not on the instrument itself.' });
const wrong = faultsOf(sheet);
if (wrong.length) throw new Error(wrong.join('; '));
writeFileSync(out, JSON.stringify(sheet));
console.log(results.length + ' checks read, ' + JSON.stringify(countsOf(rowsOf(sheet, emptyHistory()))));
