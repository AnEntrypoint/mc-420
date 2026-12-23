import { spawn, spawnSync } from 'node:child_process';
import { createHmac } from 'node:crypto';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'node:fs';
import http from 'node:http';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const repo = join(dirname(fileURLToPath(import.meta.url)), '../..');
const [server, simulator, scratch] = process.argv.slice(2);
if (!scratch) { console.error('usage: node test/portal/protocol.mjs <aloop-portal> <simulator> <scratch dir>'); process.exit(2); }
mkdirSync(scratch, { recursive: true });
const root = mkdtempSync(join(scratch, 'portal-'));
const dir = (name) => { const path = join(root, name); mkdirSync(path, { recursive: true }); return path; };
const port = 20000 + process.pid % 20000;
const statusPort = port + 1;
const etc = dir('etc'), run = dir('run'), drive = dir('drive'), web = dir('web'), media = dir('media');
const children = [];
let failures = 0;
const check = (name, good, detail = '') => { console.log((good ? 'ok   ' : 'FAIL ') + name + (good || !detail ? '' : ': ' + detail)); if (!good) failures++; };
const pause = (ms) => new Promise((done) => setTimeout(done, ms));

const wav = (frames) => {
  const b = Buffer.alloc(44 + frames * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + frames * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(48000, 24); b.writeUInt32LE(96000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(frames * 2, 40);
  return b;
};
writeFileSync(join(etc, 'aloop.conf'), '[audio]\nblock_size = 64\n[midi]\n# midi_clock_lead_us = 24000\n');
writeFileSync(join(etc, 'aloop-board'), 'opi-prime\n');
writeFileSync(join(etc, 'hostname'), 'ticker\n');
writeFileSync(join(etc, 'aloop-audio-setups.conf'), 'usb|opi-prime|||usb|||||48000|||\n');
writeFileSync(join(media, 'audio-setup.txt'), 'usb\n');
writeFileSync(join(web, 'index.html'), '<!doctype html><title>MC-420</title>');
writeFileSync(join(web, 'index.html.br'), 'packed');
writeFileSync(join(web, 'settings.json'), readFileSync(join(repo, 'web/settings.json')));
writeFileSync(join(web, 'assets.tsv'), '/\ttext/html; charset=utf-8\tindex.html\tabc123\tcheck\n');
mkdirSync(join(drive, 'aloop-performances/one'), { recursive: true });
writeFileSync(join(drive, 'aloop-performances/one/performance.json'), JSON.stringify({ format: 1, order: 3, button: 2, tempo_bpm: 120, beats: 16, loops: [{ file: 'a.wav' }] }));
writeFileSync(join(drive, 'aloop-performances/one/a.wav'), wav(1000));
mkdirSync(join(media, 'factory-kits/edm'), { recursive: true });
writeFileSync(join(media, 'factory-kits/edm/kit.json'), JSON.stringify({ kit: 'edm', title: 'EDM', slots: { 0: { file: 'kick.wav', gain: 0.5 } } }));
writeFileSync(join(media, 'factory-kits/edm/kick.wav'), wav(10));

const start = (file, args) => {
  const child = spawn(file, args, { env: { ...process.env, ALOOP_PORTAL_TEST_DRIVE: '1', SIM_BLUETOOTH: '1' }, stdio: ['ignore', 'pipe', 'pipe'] });
  child.text = '';
  child.stdout.on('data', (d) => { child.text += d; });
  child.stderr.on('data', (d) => { child.text += d; });
  children.push(child);
  return child;
};
const get = (path, options = {}) => new Promise((done, fail) => {
  const request = http.request({ host: '127.0.0.1', port, path, agent: false, ...options }, (answer) => {
    const parts = [];
    answer.on('data', (p) => parts.push(p));
    answer.on('end', () => done({ status: answer.statusCode, headers: answer.headers, body: Buffer.concat(parts) }));
  });
  request.on('error', fail);
  request.end(options.body);
});

class Browser {
  events = []; binary = []; waiting = new Map(); next = 1;
  constructor() {
    this.socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
    this.socket.binaryType = 'arraybuffer';
    this.socket.onmessage = ({ data }) => {
      if (typeof data !== 'string') { this.binary.push(new Uint8Array(data)); return; }
      const m = JSON.parse(data);
      if (m.ev) { this.events.push(m); return; }
      const [done, fail] = this.waiting.get(m.id);
      this.waiting.delete(m.id);
      if ('e' in m) fail(new Error(m.e)); else done(m.r);
    };
  }
  call(m, p = {}) { const id = this.next++; return new Promise((done, fail) => { this.waiting.set(id, [done, fail]); this.socket.send(JSON.stringify({ id, m, p })); }); }
  async event(name) { for (let i = 0; i < 100; i++) { const at = this.events.findIndex((e) => e.ev === name); if (at >= 0) return this.events.splice(at, 1)[0]; await pause(30); } throw new Error('no ' + name + ' event'); }
}
const refused = (promise) => promise.then(() => '', (e) => e.message);
const contextSwitches = (pid) => Number(/^voluntary_ctxt_switches:\s+(\d+)/m.exec(readFileSync('/proc/' + pid + '/status', 'utf8'))[1]);

try {
  const sim = start(simulator, [run, String(statusPort)]);
  for (let i = 0; i < 100 && !sim.text.includes('ready'); i++) await pause(30);
  const args = ['--port', port, '--status-port', statusPort, '--etc', etc, '--run', run, '--drive', drive, '--web', web, '--media', media, '--restart-sound', 'touch ' + join(root, 'restarted'), '--reboot', 'true'].map(String);
  const portal = start(server, args);
  for (let i = 0; i < 100 && !portal.text.includes('serving'); i++) await pause(30);

  const runToken = join(run, 'remote-token'), keptToken = join(media, 'aloop-portal/remote-token');
  const tokenIn = (path) => existsSync(path) ? readFileSync(path, 'utf8').trim() : '';
  const settled = async (good) => { for (let i = 0; i < 100 && !good(); i++) await pause(30); return good(); };
  const isPrivate = (path) => (statSync(path).mode & 0o777) === 0o600;
  const madeToken = tokenIn(runToken);
  check('the first start makes a token for this device', /^[0-9a-f]{32}$/.test(madeToken) && isPrivate(runToken));
  check('and keeps it where only root reads it', await settled(() => tokenIn(keptToken) === madeToken) && isPrivate(keptToken));

  const page = await get('/');
  check('the page is served', page.status === 200 && page.body.toString().includes('MC-420'), String(page.status));
  check('brotli is chosen when accepted', (await get('/', { headers: { 'accept-encoding': 'gzip, br' } })).headers['content-encoding'] === 'br');
  check('an unchanged page answers 304', (await get('/', { headers: { 'if-none-match': '"abc123"' } })).status === 304);
  check('a missing file is 404', (await get('/none.js')).status === 404);
  const probe = { headers: { host: 'connectivitycheck.gstatic.com' } };
  const before = await get('/generate_204', probe);
  check('a phone probe opens the welcome page', before.status === 302 && before.headers.location === 'http://127.0.0.1:' + port + '/welcome', before.headers.location);
  await get('/captive/continue', { method: 'POST' });
  check('Android sees internet after Continue', (await get('/generate_204', probe)).status === 204);
  check('Apple sees Success after Continue', (await get('/hotspot-detect.html', { headers: { host: 'captive.apple.com' } })).body.toString().includes('Success'));
  check('Windows sees its text after Continue', (await get('/connecttest.txt', { headers: { host: 'www.msftconnecttest.com' } })).body.toString() === 'Microsoft Connect Test');
  const upgrade = { connection: 'Upgrade', upgrade: 'websocket', 'sec-websocket-key': 'dGhlIHNhbXBsZSBub25jZQ==', 'sec-websocket-version': '13' };
  check('another site cannot open the socket', (await get('/ws', { headers: { ...upgrade, origin: 'http://evil.example' } })).status === 403);

  const one = new Browser();
  const hello = await one.event('hello');
  check('hello names the board', hello.board === 'opi-prime' && hello.keeps === true, JSON.stringify(hello));
  check('settings need a paired browser', (await refused(one.call('settings.get'))).includes('pair'));
  await one.call('view', { visible: true, monitor: false });
  await pause(400);
  const full = one.binary.find((m) => m[0] === 0);
  check('the first frame is whole', full && full.length === 441 && new DataView(full.buffer).getUint32(1, true) === 0x3032344D, String(full && full.length));
  check('later frames are deltas', one.binary.some((m) => m[0] === 1) && one.binary.filter((m) => m[0] === 0).length === 1);
  one.socket.send(new Uint8Array([3, 0x90, 2, 100]));
  const clock = new Uint8Array(9);
  clock[0] = 2;
  new DataView(clock.buffer).setFloat64(1, 1234.5, true);
  one.socket.send(clock);
  await pause(100);
  const echo = one.binary.find((m) => m[0] === 2);
  check('the clock answers with device time', echo && echo.length === 17 && new DataView(echo.buffer).getFloat64(1, true) === 1234.5);

  const pairing = one.call('pair', { name: 'Test phone' });
  const ask = await one.event('approve');
  check('pairing shows three notes', ask.notes.length === 3 && ask.notes.every((n) => n >= 0 && n < 12));
  const early = await Promise.race([pairing.then(() => 'paired', () => 'refused'), pause(500).then(() => 'waiting')]);
  check('nobody is paired before approval', early === 'waiting', early);
  await one.call('pair.cancel');

  const key = 'b'.repeat(64);
  const access = 'aa11\t' + key + '\tFirst\nbb22\t' + key + '\tSecond\n';
  portal.kill('SIGTERM');
  await new Promise((done) => portal.once('exit', done));
  mkdirSync(join(media, 'aloop-portal'), { recursive: true });
  writeFileSync(join(media, 'aloop-portal/access.conf'), access);
  writeFileSync(keptToken, 'c'.repeat(32) + '\n', { mode: 0o600 });
  const second = start(server, args);
  for (let i = 0; i < 100 && !second.text.includes('serving'); i++) await pause(30);
  const two = new Browser();
  const { nonce } = await two.event('hello');
  check('a wrong key is refused', (await refused(two.call('auth', { id: 'aa11', mac: '0'.repeat(64) }))).length === 32);
  const three = new Browser();
  const shownTokens = [madeToken];
  const tokenChecks = async () => {
    const before = await three.call('access.list');
    check('a paired browser sees the same token after a restart of the portal, also when an older one was still on the card', before.remoteToken === madeToken && before.remoteTokenSetBy === 'device' && await settled(() => tokenIn(keptToken) === madeToken));
    check('an unpaired one cannot make a new one', (await refused(two.call('access.token.new'))).includes('pair') && (await refused(two.call('access.list'))).includes('pair'));
    const made = await three.call('access.token.new');
    check('the browser hears that the card has it', made.kept === true && tokenIn(keptToken) !== madeToken);
    const after = (await three.call('access.list')).remoteToken;
    shownTokens.push(after);
    check('the button makes a new token that counts at once', /^[0-9a-f]{32}$/.test(after) && after !== madeToken && tokenIn(runToken) === after && isPrivate(runToken));
    check('and is kept', await settled(() => tokenIn(keptToken) === after) && isPrivate(keptToken));
    const conf = readFileSync(join(etc, 'aloop.conf'), 'utf8');
    writeFileSync(join(etc, 'aloop.conf'), conf + '[remote]\ntoken = chosen-by-owner\n');
    const own = await three.call('access.list');
    check("an owner's token is shown as theirs and not replaced", own.remoteToken === 'chosen-by-owner' && own.remoteTokenSetBy === 'owner' && (await refused(three.call('access.token.new'))).includes('aloop.conf') && tokenIn(keptToken) === after);
    writeFileSync(join(etc, 'aloop.conf'), conf + '[remote]\ntoken =\n');
    const off = await three.call('access.list');
    check('an empty line switches it off', off.remoteToken === '' && off.remoteTokenSetBy === 'off');
    writeFileSync(join(etc, 'aloop.conf'), conf);
  };
  const other = await three.event('hello');
  const signed = await three.call('auth', { id: 'aa11', mac: createHmac('sha256', key).update(other.nonce).digest('hex') });
  check('a paired browser signs in', signed.name === 'First', nonce);

  check('a number out of range is refused', (await refused(three.call('settings.set', { values: { midi_clock_lead_us: '900000' } }))).includes('between'));
  check('an unknown setting is refused', (await refused(three.call('settings.set', { values: { nonsense: '1' } }))).includes('not a setting'));
  const live = await three.call('settings.set', { values: { midi_clock_lead_us: '21000' } });
  await pause(100);
  check('the clock lead applies at once', live.stale === false && sim.text.includes('clock lead 21000'), sim.text);
  const sound = await three.call('settings.set', { values: { block_size: '128' } });
  check('a sound setting asks for a restart', sound.stale === true && readFileSync(join(etc, 'aloop.conf'), 'utf8').includes('block_size = 128'));
  await three.call('undo');
  check('undo clears the restart notice', (await three.call('settings.get')).stale === false);
  check('undo puts the old value back', readFileSync(join(etc, 'aloop.conf'), 'utf8').includes('block_size = 64'));
  await three.call('sound.restart');
  check('restart runs', existsSync(join(root, 'restarted')));
  await three.call('settings.set', { values: { wifi_always_on: '1' } });
  check('always-on writes its flag', existsSync(join(run, 'wifi-always-on')));
  for (let i = 0; i < 50 && !readFileSync(join(media, 'aloop-portal/settings.conf'), 'utf8').includes('wifi_always_on'); i++) await pause(30);
  writeFileSync(join(etc, 'aloop.conf'), '[audio]\nblock_size = 64\n[midi]');
  spawnSync(server, ['restore', ...args]);
  check('settings come back after power off, also into a file without a final newline', /^\[midi\]\nmidi_clock_lead_us = 21000\n/m.test(readFileSync(join(etc, 'aloop.conf'), 'utf8')));

  const listed = await three.call('drive.list');
  check('performances are listed', listed.performances.length === 1 && listed.performances[0].bpm === 120, JSON.stringify(listed));
  await three.call('drive.title', { name: 'one', title: 'Sunset "live"' });
  check('a performance is renamed', (await three.call('drive.list')).performances[0].title === 'Sunset "live"');
  await three.call('drive.delete', { name: 'one' });
  check('a performance is deleted', (await three.call('drive.list')).performances.length === 0);
  await three.call('undo');
  await pause(200);
  check('undo brings it back', (await three.call('drive.list')).performances.length === 1);
  check('a path outside the drive is refused', (await refused(three.call('drive.delete', { name: '../../etc' }))).length > 0);
  const link = await three.call('ticket', { kind: 'performance', name: 'one' });
  const tar = await get(link);
  writeFileSync(join(root, 'one.tar'), tar.body);
  const names = spawnSync('tar', ['-tf', join(root, 'one.tar')], { encoding: 'utf8' });
  check('a performance downloads as a tar', names.status === 0 && names.stdout.includes('one/a.wav'), names.stderr);
  check('a download link works once', (await get(link)).status === 401);
  const up = await three.call('ticket', { kind: 'sample', kit: 'edm', slot: 3, name: 'My snare' });
  const sent = await get(up, { method: 'POST', body: wav(30000), headers: { 'content-length': 60044 } });
  const kit = JSON.parse(readFileSync(join(media, 'factory-kits/edm/kit.json'), 'utf8'));
  check('a sample lands in its slot', sent.status === 204 && kit.slots[3].name === 'My snare' && kit.slots[0].gain === 0.5, String(sent.status));
  await three.call('kits.title', { kit: 'edm', title: 'My kit' });
  check('a kit is renamed', (await three.call('kits.list'))[0].title === 'My kit');
  const kitTar = await get(await three.call('ticket', { kind: 'kit', name: 'edm' }));
  check('a kit downloads', kitTar.status === 200 && kitTar.body.includes('edm/kick.wav'));
  await three.call('kits.reset', { kit: 'edm' });
  const factory = (await three.call('kits.list'))[0];
  check('a kit goes back to factory', factory.title === 'EDM' && factory.changed === false && factory.slots[3].file === '');
  await three.call('undo');
  await pause(200);
  check('undo brings the changed kit back', (await three.call('kits.list'))[0].slots[3].name === 'My snare');
  const junk = await three.call('ticket', { kind: 'sample', kit: 'edm', slot: 4, name: 'junk' });
  check('a file that is not sound is refused', (await get(junk, { method: 'POST', body: 'not a wave file', headers: { 'content-length': 15 } })).status === 400);
  check('no upload is left behind', !readdirSync(run).some((n) => n.startsWith('portal-upload')));
  check('status comes from the instrument', (await three.call('status')).link.bpm === 120);
  check('Bluetooth keyboards are listed', JSON.stringify((await three.call('bluetooth.list')).map((k) => k.name)) === '["SMK-37 Pro"]');
  const nearby = await three.call('bluetooth.nearby');
  check('unrecognised keyboards nearby are offered by a plain name', nearby.length === 1 && nearby[0].name === 'Piano ??2');
  await three.call('bluetooth', { do: 'choose', address: nearby[0].address, type: nearby[0].type });
  await three.call('bluetooth', { do: 'pair' });
  await three.call('bluetooth', { do: 'passkey', digits: '123456' });
  await three.call('bluetooth', { do: 'forget', address: '000000000000', type: 0 });
  await three.call('bluetooth.list');
  check('a keyboard is forgotten', (await three.call('bluetooth.list')).length === 0);
  await tokenChecks();
  await three.call('map.set', { text: 'controller Test|note 0 1 note 0 2 direct\n' });
  const backup = await three.call('backup.get');
  await three.call('map.set', { text: '' });
  await three.call('backup.set', backup);
  check('a backup restores the map', (await three.call('map.get')).startsWith('controller Test'));

  await three.call('view', { visible: true, monitor: true });
  three.socket.send(new Uint8Array([3, 0x90, 98, 100]));
  await pause(300);
  check('the live view shows incoming MIDI', three.binary.some((m) => m[0] === 5 && m.length === 49));
  const take = (type, note) => three.socket.send(new Uint8Array([3, type | 15, note, type === 0x90 ? 127 : 0]));
  const takeLight = async (browser) => { await pause(250); await browser.call('view', { visible: false }); browser.binary.length = 0; await browser.call('view', { visible: true, monitor: false }); await pause(300); return browser.binary.find((m) => m[0] === 0)?.[1 + 280 + 65]; };
  const watcher = new Browser();
  await watcher.event('hello');
  take(0x90, 65);
  check('a take on trial starts with the press', await takeLight(watcher) === 5);
  take(0x80, 65);
  check('letting go early drops it', await takeLight(watcher) === 0);
  take(0x90, 65); take(0x90, 66); take(0x80, 66);
  check('a kept take goes on', await takeLight(watcher) === 3);
  take(0x80, 65);
  check('and replaces the sample when it ends', await takeLight(watcher) === 1);
  three.socket.send(new Uint8Array([3, 0x9F, 64, 127]));
  take(0x90, 65);
  await pause(200);
  three.socket.close();
  check('a browser that is lost during the trial drops its take', await takeLight(watcher) === 0);
  watcher.socket.close();
  two.socket.close();
  one.socket.close();
  check('no token is ever logged', shownTokens.every((t) => t && children.every((c) => !c.text.includes(t))));
  await pause(500);
  const from = contextSwitches(second.pid);
  await pause(3000);
  const woke = contextSwitches(second.pid) - from;
  check('nobody watching means no wakeups', woke === 0, woke + ' in 3 s');
} catch (e) {
  check('the run finished', false, e.stack);
  for (const child of children) console.log(child.text);
} finally {
  for (const child of children) child.kill('SIGTERM');
  rmSync(root, { recursive: true, force: true });
}
console.log(failures ? failures + ' checks failed' : 'all portal checks passed');
process.exit(failures ? 1 : 0);
