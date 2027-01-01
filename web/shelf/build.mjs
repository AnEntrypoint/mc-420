import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
const [checkout, out = new URL('../shelf.json', import.meta.url), shown = 'passed'] = process.argv.slice(2);
if (!checkout) { console.error('usage: node web/shelf/build.mjs <checkout of AnEntrypoint/SMK-420> [out] [state]'); process.exit(2); }
const list = JSON.parse(execFileSync('git', ['-C', checkout, 'show', 'HEAD:instrument/listen/patch/list.json'], { encoding: 'utf8' }));
const lines = (all) => all.filter((one) => one.state === shown).map(({ number, name, look }) => '\n' + JSON.stringify({ number, name, look: [look.bright, look.long, look.moving] })).join();
const more = JSON.parse(readFileSync(out, 'utf8')).more ?? [];
writeFileSync(out, '{"sounds":[' + lines(list.sounds) + '],"kits":[' + lines(list.kits) + '],"more":[' + more.map((one) => '\n' + JSON.stringify(one)).join() + ']}\n');
