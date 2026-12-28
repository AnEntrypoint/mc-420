import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { mkdirSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { labOf } from '../../docs/proofs/lab.mjs';
import { emptyHistory, remember } from '../../docs/proofs/sheet.mjs';

const [chrome, out] = process.argv.slice(2), docs = new URL('../../docs/proofs/', import.meta.url);
if (!chrome || !out) { console.error('usage: node test/proofs/look.mjs <chromium> <folder for the pictures>'); process.exit(2); }
mkdirSync(out, { recursive: true });
let failures = 0;
const check = (name, good, seen = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good ? '' : ': ' + JSON.stringify(seen))); if (!good) failures++; };

const passed = { name: 'a check that knows its fault', result: 'passed', fault: 'caught', at: '2026-12-24T03:00:00Z' }, HTML = '<img src=x onerror=document.title="broken">';
const sheet = (n, functions, more = {}) => ({ instrument: 'MC-420', commit: String(n).repeat(40), run: 'https://github.com/x/y/actions/runs/' + n, made: '2026-12-24T0' + n + ':00:00Z', packages: [{ name: 'aloop-pi4.img.gz', sha256: 'ab'.repeat(32) }], functions, ...more });
const many = (n, broken) => sheet(n, Array.from({ length: 60 }, (_, i) => ({ id: 'f' + i, group: ['LIVE', 'DRUM', 'LOOP'][i % 3], name: 'FUNCTION ' + i, state: i === 7 ? 'unknown' : 'proven', off: i === 8, checks: i === 7 ? [] : [{ ...passed, result: broken && i === 5 ? 'failed' : 'passed' }] })).concat({ id: 'html', group: 'TEXT', name: HTML, state: 'unknown', checks: [] }), { note: HTML });
const history = [1, 2, 3, 4].reduce((h, n) => remember(h, many(n, n === 4)), emptyHistory());
const played = (name, verdict, checks) => JSON.stringify({ function: name, verdict, build: 'bbe0cea1', at: '2026-12-24T02:00:00Z', run: 'night-24', checks });
const lab = labOf([[played('f1', 'proven'), played('f2', 'proven', [{ name: HTML, result: 'passed', fault: 'caught' }]), played('f3', 'wrong'), played('gone', 'proven')].join('\n')], many(1).functions.map((f) => f.id));
const SCENES = {
  lab: { 'proofs.json': JSON.stringify(many(4)), 'history.json': JSON.stringify(history), 'lab.json': JSON.stringify(lab) },
  red: { 'proofs.json': JSON.stringify(many(4, true)), 'history.json': JSON.stringify(history) },
  green: { 'proofs.json': JSON.stringify(sheet(1, [{ id: 'a', group: 'LIVE', name: 'LEVEL', state: 'proven', checks: [passed] }])) },
  none: {},
  torn: { 'proofs.json': '{"functions":[' },
  empty: { 'proofs.json': JSON.stringify(sheet(1, [])) },
};
let scene = SCENES.none;
const TYPES = { html: 'text/html; charset=utf-8', mjs: 'text/javascript', json: 'application/json' };
const server = createServer((ask, answer) => {
  const name = ask.url.split('?')[0].slice(1) || 'index.html', body = name.endsWith('.json') ? scene[name] : ['index.html', 'sheet.mjs', 'lab.mjs'].includes(name) ? readFileSync(new URL(name, docs)) : undefined;
  answer.writeHead(body === undefined ? 404 : 200, { 'content-type': TYPES[name.split('.').at(-1)] ?? 'text/plain' });
  answer.end(body);
});
await new Promise((ready) => server.listen(0, '127.0.0.1', ready));
const browser = spawn(chrome, ['--headless=new', '--no-sandbox', '--disable-gpu', '--remote-debugging-port=0', '--user-data-dir=' + mkdtempSync(join(tmpdir(), 'look-')), 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
const port = await new Promise((found, lost) => { browser.on('exit', () => lost(new Error('the browser ended'))); browser.stderr.on('data', (d) => { const m = /ws:\/\/127\.0\.0\.1:(\d+)/.exec(d); if (m) found(m[1]); }); });
const page = (await (await fetch('http://127.0.0.1:' + port + '/json')).json()).find((t) => t.type === 'page'), socket = new WebSocket(page.webSocketDebuggerUrl), waiting = new Map();
await new Promise((open) => { socket.onopen = open; });
let count = 0;
socket.onmessage = (m) => { const d = JSON.parse(m.data); waiting.get(d.id)?.(d.result); };
const send = (method, params = {}) => new Promise((done) => { waiting.set(++count, done); socket.send(JSON.stringify({ id: count, method, params })); });
const run = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true })).result?.value;
async function look(name, width, height) {
  scene = SCENES[name];
  await send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 2, mobile: width < 600 });
  await send('Page.navigate', { url: 'http://127.0.0.1:' + server.address().port + '/?' + ++count });
  for (let i = 0; i < 100 && await run("!document.querySelector('#verdict') || document.querySelector('#verdict').textContent.startsWith('Reading')"); i++) await new Promise((r) => setTimeout(r, 50));
  writeFileSync(join(out, name + '-' + width + '.png'), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64'));
  return JSON.parse(await run("JSON.stringify({verdict:document.querySelector('#verdict').textContent,colour:document.querySelector('#verdict').className,rows:[...document.querySelectorAll('.rows > li')].map(r=>r.querySelector('.state')?.textContent),images:document.images.length,title:document.title,note:document.querySelector('#note').textContent,wide:document.documentElement.scrollWidth>innerWidth})"));
}
try {
  for (const [w, h] of [[390, 844], [1280, 800]]) {
    const red = await look('red', w, h);
    check('red first at ' + w, red.verdict === '1 wrong, 2 not known' && red.colour.includes('wrong') && red.rows.length === 61 && red.rows.slice(0, 5).join() === 'Wrong,Not known,Not known,Off,Proven', { ...red, rows: red.rows.slice(0, 5) });
    check('text of a sheet stays text at ' + w, red.images === 0 && red.title === 'Proofs | MC-420' && red.note === HTML, red.title);
    const bench = await look('lab', w, h), said = JSON.parse(await run("JSON.stringify([...document.querySelectorAll('.lab')].map(l=>l.closest('li').querySelector('.name').textContent+'|'+l.querySelector('b').textContent))"));
    check('nights on the lab MC-420 stand apart, wrong ones first, at ' + w, said.join() === 'DRUM FUNCTION 1|Played right,LIVE FUNCTION 3|Wrong,LOOP FUNCTION 2|Proven'.split(',').sort((a, b) => b.includes('Wrong') - a.includes('Wrong')).join() && bench.verdict.startsWith('1 wrong on the lab MC-420') && bench.colour.includes('wrong') && !bench.wide && bench.images === 0, { said, verdict: bench.verdict });
    check('a line of the lab that names nothing is said', (await run("document.querySelector('#facts').textContent")).includes('no such function: gone'));
    check('nothing is wider than the screen at ' + w, !red.wide);
  }
  check('a function is found and a state chosen', await run("(()=>{const s=document.querySelector('input[type=search]');s.value='function 5';s.dispatchEvent(new Event('input'));const a=document.querySelectorAll('.rows > li').length;s.value='';s.dispatchEvent(new Event('input'));document.querySelector('.tools button').click();return a+','+document.querySelectorAll('.rows > li').length})()") === '11,1');
  check('a row opens from the keyboard and names its checks', await run("(()=>{const d=document.querySelector('details');d.querySelector('summary').focus();const f=document.activeElement===d.querySelector('summary');d.open=true;return f&&d.innerText.includes('its planted fault turned it red')})()"));
  const green = await look('green', 390, 844), none = await look('none', 390, 844), torn = await look('torn', 390, 844), empty = await look('empty', 390, 844);
  check('all proven is green', green.colour.includes('proven') && green.verdict === 'Every function that is on is proven', green);
  check('no sheet, a torn one and an empty one are said in words and never green', none.verdict === 'No proof sheet yet' && torn.verdict === 'The proof sheet could not be read' && empty.verdict === torn.verdict && ![none, torn, empty].some((s) => s.colour.includes('proven')), { none, torn, empty });
} finally { browser.removeAllListeners('exit'); browser.kill(); server.close(); socket.close(); }
process.exit(failures ? 1 : 0);
