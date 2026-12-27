import { spawn } from 'node:child_process';
import { createHmac } from 'node:crypto';
import dgram from 'node:dgram';
import { mkdirSync, mkdtempSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const repo = join(dirname(fileURLToPath(import.meta.url)), '../..');
const [server, simulator, scratch] = process.argv.slice(2);
if (!scratch) { console.error('usage: node test/portal/hostile.mjs <aloop-portal> <simulator> <scratch dir>'); process.exit(2); }
mkdirSync(scratch, { recursive: true });
const root = mkdtempSync(join(scratch, 'hostile-'));
const dir = (name) => { const path = join(root, name); mkdirSync(path, { recursive: true }); return path; };
let nextPort = 20000 + (process.pid * 7) % 20000;
const children = [];
let failures = 0;
const check = (name, good, detail = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good || !detail ? '' : ': ' + detail)); if (!good) failures++; };
const pause = (ms) => new Promise((done) => setTimeout(done, ms));
const within = (ms, promise) => Promise.race([promise, pause(ms).then(() => { throw new Error('no answer in ' + ms + ' ms'); })]);

const start = (file, args, env = {}) => {
  const child = spawn(file, args, { env: { ...process.env, ALOOP_PORTAL_TEST_DRIVE: '1', ...env }, stdio: ['pipe', 'pipe', 'pipe'] });
  child.text = '';
  child.stdout.on('data', (d) => { child.text += d; });
  child.stderr.on('data', (d) => { child.text += d; });
  children.push(child);
  return child;
};
const said = async (child, what) => { for (let i = 0; i < 200 && !child.text.includes(what); i++) await pause(25); return child.text.includes(what); };

const key = 'ab'.repeat(32);
async function instrument(name, { paired = true, statusPort = 0, env = {} } = {}) {
  const etc = dir(name + '/etc'), run = dir(name + '/run'), drive = dir(name + '/drive'), web = dir(name + '/web'), media = dir(name + '/media');
  writeFileSync(join(etc, 'aloop.conf'), '[audio]\nblock_size = 64\n');
  writeFileSync(join(etc, 'aloop-board'), 'opi-prime\n');
  writeFileSync(join(etc, 'hostname'), 'ticker\n');
  writeFileSync(join(web, 'index.html'), '<!doctype html><title>MC-420</title>');
  writeFileSync(join(web, 'big.bin'), Buffer.alloc(512 * 1024, 7));
  writeFileSync(join(web, 'huge.bin'), Buffer.alloc(16 * 1024 * 1024, 7));
  writeFileSync(join(web, 'settings.json'), readFileSync(join(repo, 'web/settings.json')));
  writeFileSync(join(web, 'assets.tsv'), '/\ttext/html; charset=utf-8\tindex.html\tabc123\tcheck\n/big.bin\tapplication/octet-stream\tbig.bin\tdef456\tcheck\n/huge.bin\tapplication/octet-stream\thuge.bin\tghi789\tcheck\n');
  mkdirSync(join(media, 'aloop-portal'), { recursive: true });
  if (paired) writeFileSync(join(media, 'aloop-portal/access.conf'), 'aa11\t' + key + '\tOwner\n');
  mkdirSync(join(drive, 'aloop-performances/one'), { recursive: true });
  writeFileSync(join(drive, 'aloop-performances/one/performance.json'), JSON.stringify({ format: 1, order: 1, button: 0, tempo_bpm: 120, beats: 16, loops: [] }));
  writeFileSync(join(media, 'audio-setup.txt'), 'usb\n');
  const simStatus = nextPort++, port = nextPort++;
  const sim = start(simulator, [run, String(simStatus)], env);
  if (!await said(sim, 'simulator ready')) throw new Error('the simulator did not start: ' + sim.text);
  const portal = start(server, ['--port', port, '--status-port', statusPort || simStatus, '--etc', etc, '--run', run, '--drive', drive, '--web', web, '--media', media, '--restart-sound', 'true', '--reboot', 'true'].map(String));
  if (!await said(portal, 'serving')) throw new Error('the portal did not start: ' + portal.text);
  return { port, portal, sim, media, run };
}

class Browser {
  events = []; waiting = new Map(); next = 1; closed = false;
  constructor(port) {
    this.socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
    this.socket.binaryType = 'arraybuffer';
    this.socket.onmessage = ({ data }) => {
      if (typeof data !== 'string') return;
      const m = JSON.parse(data);
      if (m.ev) { this.events.push(m); return; }
      const [done, fail] = this.waiting.get(m.id);
      this.waiting.delete(m.id);
      if ('e' in m) fail(new Error(m.e)); else done(m.r);
    };
    const gone = () => { this.closed = true; for (const [, fail] of this.waiting.values()) fail(new Error('the connection dropped')); this.waiting.clear(); };
    this.socket.onclose = gone;
    this.socket.onerror = gone;
  }
  async event(name) { for (let i = 0; i < 100; i++) { const at = this.events.findIndex((e) => e.ev === name); if (at >= 0) return this.events.splice(at, 1)[0]; if (this.closed) break; await pause(30); } throw new Error('no ' + name + ' event'); }
  call(m, p = {}, ms = 3000) {
    if (this.closed) return Promise.reject(new Error('the connection dropped'));
    const id = this.next++;
    return within(ms, new Promise((done, fail) => { this.waiting.set(id, [done, fail]); this.socket.send(JSON.stringify({ id, m, p })); }));
  }
  async signIn() { const { nonce } = await this.event('hello'); await this.call('auth', { id: 'aa11', mac: createHmac('sha256', key).update(nonce).digest('hex') }); return this; }
}
const settled = (promise) => promise.then((r) => ({ r }), (e) => ({ e: e.message }));
const rss = (child) => Number(/VmRSS:\s+(\d+)/.exec(readFileSync('/proc/' + child.pid + '/status', 'utf8'))[1]);
const openFiles = (child) => readdirSync('/proc/' + child.pid + '/fd').length;
const get = (port, path) => within(3000, new Promise((done, fail) => {
  const request = http.request({ host: '127.0.0.1', port, path, agent: false }, (answer) => { let size = 0; answer.on('data', (d) => { size += d.length; }); answer.on('end', () => done({ status: answer.statusCode, size })); });
  request.on('error', fail);
  request.end();
}));
const open = (port) => new Promise((done, fail) => { const s = net.connect(port, '127.0.0.1', () => done(s)); s.on('error', fail); });

async function titlesStayReadable() {
  const i = await instrument('titles');
  for (const [what, title, clean] of [['cut inside a letter', 'a' + '\u00e9'.repeat(60), true], ['with half an emoji', 'kick \ud83d', false]]) {
    const b = await new Browser(i.port).signIn();
    await b.call('drive.title', { name: 'one', title });
    const listed = await settled(b.call('drive.list'));
    const named = listed.r?.performances[0]?.title ?? '';
    check('a title ' + what + ' leaves the drive page readable', !!listed.r && !b.closed && named.length > 0 && !(clean && named.includes('\ufffd')), listed.e ?? named);
    const history = await settled(b.call('history'));
    check('and the history of it (' + what + ')', !!history.r && !b.closed, history.e);
    b.socket.close();
  }
}

async function unreadAnswersStayBounded() {
  const i = await instrument('pipeline');
  await get(i.port, '/');
  const files = openFiles(i.portal), memory = rss(i.portal);
  const stranger = await open(i.port);
  stranger.pause();
  stranger.write('GET /big.bin HTTP/1.1\r\n\r\n'.repeat(5000));
  await pause(1000);
  const moreFiles = openFiles(i.portal) - files, more = rss(i.portal) - memory;
  check('requests sent in a row and never read hold one file open, not one each', moreFiles <= 3, moreFiles + ' more open files');
  check('and no more than a little memory', more < 4000, more + ' kB more');
  const other = await settled(get(i.port, '/'));
  check('others are still served', other.r?.status === 200, other.e);
  stranger.destroy();

  const polite = await open(i.port);
  let got = 0;
  polite.on('data', (d) => { got += d.length; });
  polite.write('GET /big.bin HTTP/1.1\r\n\r\n'.repeat(5));
  for (let n = 0; n < 100 && got < 5 * 512 * 1024; n++) await pause(30);
  await pause(100);
  check('a client that reads gets an answer for every request it sent in a row', got > 5 * 512 * 1024 && got < 5 * 513 * 1024, got + ' bytes');
  polite.destroy();
  const halfClosed = await open(i.port);
  let answered = '';
  halfClosed.on('data', (d) => { answered += d; });
  halfClosed.end('GET / HTTP/1.1\r\n\r\nGET / HTTP/1.1\r\n\r\n');
  await pause(500);
  check('also when it has finished sending', answered.split('HTTP/1.1 200').length === 3, answered.slice(0, 80));

  const patient = await open(i.port);
  let received = 0, ended = false;
  patient.on('end', () => { ended = true; });
  patient.pause();
  patient.end('GET /huge.bin HTTP/1.1\r\n\r\n');
  await pause(500);
  patient.on('data', (d) => { received += d.length; });
  patient.resume();
  for (let n = 0; n < 100 && !ended; n++) await pause(30);
  check('and one whose answer takes a while to leave is let go once it has all of it', ended && received > 16 * 1024 * 1024, received + ' bytes, ' + (ended ? 'closed' : 'left open'));
  patient.destroy();
}

async function echoesStayBounded() {
  const i = await instrument('echo');
  await get(i.port, '/');
  const memory = rss(i.portal);
  const stranger = await open(i.port);
  let lost = false;
  stranger.on('error', () => { lost = true; });
  stranger.on('close', () => { lost = true; });
  stranger.write('GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nOrigin: http://127.0.0.1\r\nSec-WebSocket-Key: aGVsbG8gd29ybGQgaGVsbA==\r\n\r\n');
  await pause(100);
  stranger.pause();
  const one = Buffer.concat([Buffer.from([0x89, 0x80 | 125, 0, 0, 0, 0]), Buffer.alloc(125, 1)]);
  const many = Buffer.concat(Array(2000).fill(one));
  let peak = 0;
  for (let n = 0; n < 120 && !lost; n++) {
    stranger.write(many);
    await pause(10);
    peak = Math.max(peak, rss(i.portal) - memory);
  }
  stranger.resume();
  await pause(200);
  check('a socket that pings and never reads is dropped', lost);
  check('before its answers take more than a few megabytes', peak < 6000, peak + ' kB');
}

async function forgedStatusIsIgnored() {
  const status = dgram.createSocket('udp4'), forger = dgram.createSocket('udp4');
  await new Promise((done) => status.bind(0, '127.0.0.1', done));
  await new Promise((done) => forger.bind(0, '127.0.0.1', done));
  status.on('message', (m, from) => {
    forger.send('{"forged":true},"ev":"revoked"', from.port, from.address);
    setTimeout(() => status.send('{"real":true}', from.port, from.address), 100);
  });
  const i = await instrument('status', { statusPort: status.address().port });
  const b = await new Browser(i.port).signIn();
  const answer = await settled(b.call('status'));
  check('a status reply from anybody but the instrument is not passed to the page', answer.r?.real === true && !b.events.some((e) => e.ev === 'revoked'), JSON.stringify(answer.r ?? answer.e));
  b.socket.close();
  status.close();
  forger.close();
}

async function watchersCannotLockOthersOut() {
  const i = await instrument('crowd');
  const owner = await new Browser(i.port).signIn();
  const newOne = new Browser(i.port);
  await newOne.event('hello');
  await newOne.call('view', { visible: true });
  await pause(300);
  const pairing = settled(newOne.call('pair', { name: 'Second phone' }, 30000));
  await newOne.event('approve');
  const crowd = [];
  for (let n = 0; n < 80; n++) {
    const b = new Browser(i.port);
    crowd.push(b);
    await settled(b.event('hello'));
  }
  const late = new Browser(i.port);
  const signed = await settled(late.signIn());
  check('a paired browser gets in although strangers hold every place', !!signed.r, signed.e);
  const still = await settled(owner.call('access.list'));
  check('and one that was signed in keeps its place', !!still.r, still.e);
  const page = await settled(get(i.port, '/'));
  check('and the page still loads', page.r?.status === 200, page.e);
  i.sim.kill('SIGUSR1');
  const paired = await pairing;
  check('and one that is waiting for the pad to be pressed is not pushed out', !!paired.r?.token, paired.e);
  newOne.socket.close();
  for (const b of [owner, late, ...crowd]) b.socket.close();
}

async function abandonedUploadIsDropped() {
  const i = await instrument('upload');
  const b = await new Browser(i.port).signIn();
  const link = await b.call('ticket', { kind: 'sample', kit: 'edm', slot: 1, name: 'half' });
  const left = () => readdirSync(join(i.run)).filter((n) => n.startsWith('portal-upload')).length;
  const half = await open(i.port);
  half.resume();
  half.write('POST ' + link + ' HTTP/1.1\r\nContent-Length: 100000\r\n\r\n' + 'R'.repeat(5000));
  await pause(200);
  const there = left();
  half.end();
  await pause(500);
  check('a sample whose sender gives up half way is thrown away', there === 1 && left() === 0, there + ' then ' + left());
  b.socket.close();
}

async function playingNeverApproves() {
  const i = await instrument('gesture');
  const hand = (...bytes) => i.sim.stdin.write(bytes.map((b) => b.toString(16)).join(' ') + '\n');
  const reached = (...bytes) => said(i.sim, 'instrument got ' + bytes.map((b) => b.toString(16).padStart(2, '0')).join(' '));
  const press = async (channel, note, ms) => { hand(0x90 | channel, note, 100); await pause(ms); hand(0x80 | channel, note, 0); await pause(100); };
  const asking = async (name) => {
    const b = new Browser(i.port);
    await b.event('hello');
    await b.call('view', { visible: true });
    await pause(400);
    const state = { done: null };
    const answered = settled(b.call('pair', { name }, 60000)).then((r) => { state.done = r; return r; });
    const { notes } = await b.event('approve');
    return { b, notes, state, answered };
  };

  const one = await asking('Stranger');
  await press(0, 7, 120);
  const tapped = await reached(0x90, 7, 100) && await reached(0x80, 7, 0);
  await pause(300);
  check('a tap of the approve pad while a browser asks reaches the instrument', tapped);
  check('and approves nobody', !one.state.done, JSON.stringify(one.state.done));
  for (const n of one.notes) await press(1, 60 + n, 80);
  await pause(300);
  check('nor do the three notes played one after the other', !one.state.done, JSON.stringify(one.state.done));
  hand(0x90, 7, 100);
  await pause(500);
  await press(0, 3, 100);
  await pause(3000);
  hand(0x80, 7, 0);
  await pause(400);
  check('nor the pad held for long while another pad is played', !one.state.done, JSON.stringify(one.state.done));
  hand(0x90, 0x62, 100);
  await press(0, 7, 3300);
  hand(0x80, 0x62, 0);
  await pause(400);
  check('nor the pad held with SHIFT', !one.state.done, JSON.stringify(one.state.done));
  hand(0x90, 7, 100);
  await pause(500);
  hand(0xb0, 0x30, 64);
  await pause(2900);
  hand(0x80, 7, 0);
  await pause(400);
  check('nor the pad held while a dial is turned', !one.state.done, JSON.stringify(one.state.done));
  await press(0, 7, 1000);
  await pause(300);
  check('nor the pad held for one second', !one.state.done, JSON.stringify(one.state.done));
  hand(0x90, 7, 100);
  await pause(3300);
  check('nothing is approved while the pad is still down', !one.state.done, JSON.stringify(one.state.done));
  hand(0x80, 7, 0);
  const approved = await one.answered;
  check('the pad held alone for three seconds and let go approves', !!approved.r?.token, approved.e);
  one.b.socket.close();

  hand(0x90, 7, 100);
  await pause(200);
  const early = await asking('Too early');
  await pause(3300);
  hand(0x80, 7, 0);
  await pause(400);
  check('a pad already held when the browser asks approves nothing', !early.state.done, JSON.stringify(early.state.done));
  const chord = early.notes.map((n) => 48 + n);
  for (const n of chord) hand(0x91, n, 100);
  await pause(3300);
  hand(0x81, chord[0], 0);
  const byKeys = await early.answered;
  check('the three keys held together for three seconds and let go approve', !!byKeys.r?.token, byKeys.e);
  for (const n of chord.slice(1)) hand(0x81, n, 0);
  early.b.socket.close();

  const asker = new Browser(i.port);
  await asker.event('hello');
  await asker.call('view', { visible: true });
  await pause(400);
  const answers = [];
  const ask = async () => {
    const pending = settled(asker.call('pair', { name: 'Again' }, 60000));
    const refused = await Promise.race([pending, asker.event('approve').then(() => null)]);
    if (!refused) await asker.call('pair.cancel');
    answers.push(refused?.e ?? 'asked');
  };
  await ask();
  await ask();
  await ask();
  check('the first requests that nobody approves are free, then a browser has to wait', answers[0] === 'asked' && answers[1] === 'asked' && answers[2].includes('Ask again in'), answers.join(' | '));
  const other = new Browser(i.port);
  await other.event('hello');
  const meanwhile = settled(other.call('pair', { name: 'Same address' }));
  check('also over a new connection from the same address', (await meanwhile).e?.includes('Ask again in'), JSON.stringify(await meanwhile));
  await pause(10500);
  await ask();
  await ask();
  check('after the wait it may ask again, and the next wait is longer', answers[3] === 'asked' && /Ask again in (1\d|20) s/.test(answers[4]), answers.slice(3).join(' | '));
  other.socket.close();
  asker.socket.close();
}

async function noPairingOnAnOldCount() {
  const i = await instrument('first', { paired: false, env: { SIM_CONTROLLERS: '0' } });
  const look = new Browser(i.port);
  await look.event('hello');
  await look.call('view', { visible: true });
  await pause(500);
  await look.call('view', { visible: false });
  i.sim.kill('SIGUSR2');
  await pause(2500);
  const stranger = new Browser(i.port);
  await stranger.event('hello');
  const blind = await settled(stranger.call('pair', { name: 'Stranger' }));
  check('a controller plugged in since the last page looked: a browser is not paired on the old count', !blind.r?.token, JSON.stringify(blind));
  await settled(stranger.call('pair.cancel'));
  stranger.socket.send(JSON.stringify({ id: 900, m: 'view', p: { visible: true } }));
  stranger.waiting.set(900, [() => {}, () => {}]);
  const together = await settled(stranger.call('pair', { name: 'Stranger' }));
  check('nor when it asks in the same breath as it starts to look', !together.r?.token, JSON.stringify(together));
  await settled(stranger.call('pair.cancel'));
  await pause(500);
  const looking = stranger.call('pair', { name: 'Stranger' });
  const asked = await settled(stranger.event('approve'));
  check('once it looks, the controller has to approve it', !!asked.r, asked.e);
  await settled(stranger.call('pair.cancel'));
  looking.catch(() => {});
  stranger.socket.close();

  i.sim.kill('SIGUSR2');
  const first = new Browser(i.port);
  await first.event('hello');
  await first.call('view', { visible: true });
  await pause(500);
  const admitted = await settled(first.call('pair', { name: 'First' }));
  check('with no controller the first browser that looks is still paired at once', !!admitted.r?.token, JSON.stringify(admitted));
  first.socket.close();
  look.socket.close();
}

try {
  for (const part of [titlesStayReadable, unreadAnswersStayBounded, echoesStayBounded, forgedStatusIsIgnored, watchersCannotLockOthersOut, abandonedUploadIsDropped, noPairingOnAnOldCount, playingNeverApproves]) {
    try { await part(); } catch (e) { check(part.name, false, e.message); }
    for (const child of children.splice(0)) child.kill('SIGTERM');
  }
} finally {
  for (const child of children) child.kill('SIGTERM');
}
console.log(failures ? failures + ' checks against a hostile client failed' : 'all checks against a hostile client passed');
process.exit(failures ? 1 : 0);
