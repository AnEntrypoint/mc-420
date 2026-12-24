import { spawn, execFileSync } from 'node:child_process';
import { createHmac, randomBytes } from 'node:crypto';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const [server, simulator, scratch] = process.argv.slice(2);
if (!scratch) { console.error('usage, in a network namespace of its own: node test/portal/link-lost.mjs <aloop-portal> <simulator> <scratch dir>'); process.exit(2); }
const STOP_ALL = 81, port = 18080, token = randomBytes(32).toString('hex');
mkdirSync(scratch, { recursive: true });
const root = mkdtempSync(join(scratch, 'link-lost-'));
const dir = (name) => { const path = join(root, name); mkdirSync(path, { recursive: true }); return path; };
const etc = dir('etc'), run = dir('run'), drive = dir('drive'), web = dir('web'), media = dir('media'), access = dir('media/aloop-portal');
writeFileSync(join(etc, 'aloop.conf'), '[audio]\n');
writeFileSync(join(web, 'index.html'), 'MC-420');
writeFileSync(join(web, 'settings.json'), '[]');
writeFileSync(join(web, 'assets.tsv'), '/\ttext/html\tindex.html\tabc123\tcheck\n');
writeFileSync(join(media, 'audio-setup.txt'), 'usb\n');
writeFileSync(join(access, 'access.conf'), 'aa11\t' + token + '\tTest\n');

let failures = 0;
const check = (name, good, detail = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good || !detail ? '' : ': ' + detail)); if (!good) failures++; };
const pause = (ms) => new Promise((done) => setTimeout(done, ms));
const children = [];
const start = (file, args) => {
  const child = spawn(file, args.map(String), { env: { ...process.env, ALOOP_PORTAL_TEST_DRIVE: '1' } });
  child.text = '';
  for (const stream of [child.stdout, child.stderr]) stream.on('data', (d) => { child.text += d; });
  children.push(child);
  return child;
};
const said = async (child, words, withinMs) => { const from = performance.now(); while (!child.text.includes(words)) { if (performance.now() - from > withinMs) return null; await pause(20); } return (performance.now() - from) / 1000; };
const link = (state) => execFileSync('ip', ['link', 'set', 'lo', state]);

try {
  link('up');
  const sim = start(simulator, [run, port + 1]);
  await said(sim, 'ready', 5000);
  const portal = start(server, ['--port', port, '--status-port', port + 1, '--etc', etc, '--run', run, '--drive', drive, '--web', web, '--media', media]);
  await said(portal, 'serving', 5000);
  const socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
  const answers = new Map();
  const nonce = await new Promise((done, fail) => {
    socket.onerror = () => fail(new Error('no socket'));
    socket.onmessage = ({ data }) => { if (typeof data !== 'string') return; const m = JSON.parse(data); if (m.ev === 'hello') done(m.nonce); else answers.get(m.id)?.(m); };
  });
  socket.onerror = null;
  const call = (id, m, p) => new Promise((done) => { answers.set(id, done); socket.send(JSON.stringify({ id, m, p })); });
  const signedIn = await call(1, 'auth', { id: 'aa11', mac: createHmac('sha256', token).update(nonce).digest('hex') });
  check('the browser signs in', !('e' in signedIn), signedIn.e);
  await call(2, 'view', { visible: true, monitor: false });
  socket.send(new Uint8Array([3, 0x90, STOP_ALL, 127]));
  check('STOP ALL is held', await said(sim, 'stop all held', 2000) !== null);
  check('a browser that answers keeps it for eight seconds', await said(sim, 'stop all let go', 8000) === null);
  link('down');
  const seconds = await said(sim, 'stop all let go', 40000);
  console.log('     let go ' + (seconds === null ? 'never, in 40' : seconds.toFixed(1)) + ' s after the link was lost');
  check('a browser whose link is lost lets go within four and a half seconds, without having closed', seconds !== null && seconds > 1 && seconds < 4.5);
} catch (e) {
  check('the run finished', false, e.stack);
  for (const child of children) console.log(child.text);
} finally {
  for (const child of children) child.kill('SIGTERM');
  rmSync(root, { recursive: true, force: true });
}
console.log(failures ? failures + ' checks failed' : 'portal link lost: PASS');
process.exit(failures ? 1 : 0);
