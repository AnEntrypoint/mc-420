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
const statusPort = port + 1, networkPort = port + 2;
const shippedHash = /kPublishedRootHash = "([^"]+)"/.exec(readFileSync(join(repo, 'src/storage/device_password.h'), 'utf8'))[1];
const pageCode = ['wire', 'sealed'].map((name) => readFileSync(join(repo, 'web/src', name + '.js'), 'utf8').replace(/^import .*;\n/gm, '').replace(/^export /gm, '')).join('\n');
const { sealedFor } = new Function(pageCode + '\nreturn { sealedFor };')();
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
const shippedShadow = 'root:' + shippedHash + ':19000:0:::::\nsshd:!::0:::::\n';
writeFileSync(join(etc, 'shadow'), shippedShadow, { mode: 0o640 });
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
  const child = spawn(file, args, { env: { ...process.env, ALOOP_PORTAL_TEST_DRIVE: '1', SIM_BLUETOOTH: '1', SIM_SHELF: '1' }, stdio: ['ignore', 'pipe', 'pipe'] });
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
  constructor(at = port) {
    this.socket = new WebSocket('ws://127.0.0.1:' + at + '/ws', { headers: { Origin: 'http://127.0.0.1:' + at } });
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
  check('the first frame is whole', full && full.length === 911 && new DataView(full.buffer).getUint32(1, true) === 0x3032344D, String(full && full.length));
  check('the frame tells which dials have a caught move running', full && full[1 + 101] === 1 << 5, String(full && full[1 + 101]));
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
  const rootHash = (folder = etc) => /^root:([^:]*):/m.exec(readFileSync(join(folder, 'shadow'), 'utf8'))[1];
  const passwordFile = join(media, 'aloop-portal/password');
  const change = async (browser, now, next) => browser.call('password.set', sealedFor((await browser.call('password.begin')).key, now + '\n' + next, key));
  const waitOut = async (reason) => pause(Number(/in (\d+) s/.exec(reason)?.[1] ?? 0) * 1000 + 50);
  const restoreAtStart = () => spawnSync(server, ['restore', ...args]);
  const everyFile = (folder) => readdirSync(folder, { recursive: true, withFileTypes: true }).filter((f) => f.isFile()).map((f) => readFileSync(join(f.parentPath ?? f.path, f.name), 'latin1'));
  const passwordChecks = async () => {
    const passwordNow = async (browser = three) => (await browser.call('access.list')).password;
    const settingsBefore = readFileSync(join(media, 'aloop-portal/settings.conf'), 'utf8'), driveBefore = everyFile(drive).join();
    const shipped = await passwordNow();
    check('a new device says that it has the default password', shipped.isDefault === true && shipped.lasts === true);
    check('an unpaired browser reaches nothing of it', (await Promise.all(['begin', 'set', 'reset'].map((what) => refused(two.call('password.' + what))))).every((e) => e.includes('pair')));
    check('a short password is refused', (await refused(change(three, 'mc420', '1234567'))).includes('at least 8'));
    check('what is not sealed for this browser is refused', (await refused(three.call('password.set', { key: '0'.repeat(64), box: '0'.repeat(80) }))).includes('whole'));
    const { key: serverKey } = await three.call('password.begin');
    const box = sealedFor(serverKey, 'mc420\nwrong token here', 'f'.repeat(64));
    check('nor what another token sealed', (await refused(three.call('password.set', box))).includes('whole'));

    const first = await refused(change(three, 'mc421', 'first own words'));
    check('a wrong current password changes nothing', first.includes('not the current password') && rootHash() === shippedHash && !existsSync(passwordFile), first);
    check('during the wait even the right one is not tried', (await refused(change(three, 'mc420', 'first own words'))).includes('too many') && rootHash() === shippedHash);
    await waitOut(first);
    const second = await refused(change(three, 'mc422', 'first own words'));
    await waitOut(second);
    const third = await refused(change(three, 'mc423', 'first own words'));
    check('each wrong guess waits twice as long', [first, second, third].map((e) => /in (\d+) s/.exec(e)?.[1]).join() === '1,2,4', [first, second, third].join(' / '));
    await waitOut(third);
    const guess = sealedFor((await three.call('password.begin')).key, 'mc424\nfirst own words', key);
    const together = await Promise.all([three.call('password.set', guess), three.call('password.set', guess)].map(refused));
    check('two guesses at once count as one', together.filter((e) => e.includes('not the current password')).length === 1, together.join(' / '));
    await waitOut(together.join());

    three.socket.send(new Uint8Array([3, 0x90, 4, 127, 0x80, 4, 0]));
    await pause(200);
    check('nothing is written while a take runs', (await refused(change(three, 'mc420', 'first own words'))).includes('take') && rootHash() === shippedHash && !existsSync(passwordFile));
    three.socket.send(new Uint8Array([3, 0x90, 4, 127, 0x80, 4, 0]));
    await pause(200);

    mkdirSync(passwordFile + '.new');
    check('a card that cannot be written leaves the old password in force', (await refused(change(three, 'mc420', 'first own words'))).includes('same as before') && rootHash() === shippedHash);
    rmSync(passwordFile + '.new', { recursive: true });

    three.events.length = 0;
    await change(three, 'mc420', 'first own words');
    const firstHash = rootHash();
    check('the right one changes it for root and on the card at once', firstHash !== shippedHash && firstHash.startsWith('$6$rounds=200000$') && readFileSync(passwordFile, 'utf8') === firstHash + '\n' && isPrivate(passwordFile));
    check('other accounts stay as they are', readFileSync(join(etc, 'shadow'), 'utf8').endsWith(':19000:0:::::\nsshd:!::0:::::\n'));
    await three.event('access');
    check('open pages hear of it, and the default notice goes', (await passwordNow()).isDefault === false);
    const old = await refused(change(three, 'mc420', 'second own words'));
    check('the default opens nothing any more', old.includes('not the current password'), old);
    await waitOut(old);

    writeFileSync(join(etc, 'shadow'), shippedShadow);
    restoreAtStart();
    check('after a restart, or an update that brings a new image, the own password is back', rootHash() === firstHash);
    await change(three, 'first own words', 'second öwn words');
    const secondHash = rootHash();
    check('it is still the one the page asks for', secondHash !== firstHash);

    const cutWhile = (now, fresh) => {
      for (const [path, text] of [[passwordFile, now], [passwordFile + '.new', fresh]]) if (text === null) rmSync(path, { force: true }); else writeFileSync(path, text);
      writeFileSync(join(etc, 'shadow'), shippedShadow);
      restoreAtStart();
      return rootHash();
    };
    const whole = secondHash + '\n';
    check('a power cut during the write leaves the old password or the new one, never half of one',
      Array.from({ length: whole.length }, (_, size) => size).filter((size) => size % 13 === 0 || size > whole.length - 3).every((size) => cutWhile(firstHash + '\n', whole.slice(0, size)) === firstHash)
      && cutWhile(firstHash + '\n', whole) === firstHash && cutWhile(null, whole) === secondHash && cutWhile(whole, null) === secondHash);

    three.events.length = 0;
    await three.call('view', { visible: true, monitor: false });
    const reset = three.call('password.reset'), state = Promise.race([reset.then(() => 'reset', (e) => e.message), pause(700).then(() => 'waiting')]);
    await three.event('approve');
    three.socket.send(new Uint8Array([3, 0x90, 7, 127]));
    await pause(3300);
    three.socket.send(new Uint8Array([3, 0x80, 7, 0]));
    check('a page cannot approve a reset, not even with the blinking pad', await state === 'waiting' && rootHash() === secondHash, await state);
    sim.kill('SIGUSR1');
    await Promise.race([reset, pause(6000)]);
    await three.call('view', { visible: false });
    check('a hand on the device sets the default again', rootHash() === shippedHash && !existsSync(passwordFile) && !existsSync(passwordFile + '.new') && (await passwordNow()).isDefault === true);
    check('and touches neither settings nor saved sets', readFileSync(join(media, 'aloop-portal/settings.conf'), 'utf8') === settingsBefore && everyFile(drive).join() === driveBefore);
    writeFileSync(join(etc, 'shadow'), shippedShadow);
    restoreAtStart();
    check('the reset lasts too', rootHash() === shippedHash);

    const networkEtc = dir('network-etc'), networkRun = dir('network-run'), networkMedia = dir('network-media');
    for (const name of ['aloop.conf', 'shadow', 'aloop-board', 'hostname']) writeFileSync(join(networkEtc, name), readFileSync(join(etc, name)));
    mkdirSync(join(networkRun, 'aloop-portal'));
    writeFileSync(join(networkRun, 'aloop-portal/access.conf'), access);
    const fromNetwork = start(server, ['--port', networkPort, '--status-port', statusPort, '--etc', networkEtc, '--run', networkRun, '--drive', drive, '--web', web, '--media', networkMedia, '--restart-sound', 'true', '--reboot', 'true'].map(String));
    for (let i = 0; i < 100 && !fromNetwork.text.includes('serving'); i++) await pause(30);
    const four = new Browser(networkPort);
    await four.call('auth', { id: 'aa11', mac: createHmac('sha256', key).update((await four.event('hello')).nonce).digest('hex') });
    check('a device without storage of its own says that a change ends at power-off', (await passwordNow(four)).lasts === false);
    await change(four, 'mc420', 'network own words');
    const networkHash = rootHash(networkEtc);
    check('it changes there too', networkHash !== shippedHash && (await passwordNow(four)).isDefault === false);
    await pause(300);
    check('and the USB drive gets neither the password nor its hash', everyFile(drive).every((text) => !text.includes('$6$') && !text.includes('own words')) && !readdirSync(drive, { recursive: true }).some((name) => name.includes('password')));
    four.socket.close();
    fromNetwork.kill('SIGTERM');
    const secrets = ['own words', '\u00f6wn words', 'mc42', '$6$', ...[firstHash, secondHash, networkHash].map((hash) => hash.slice(-40))];
    check('no password and no hash is ever logged', children.every((c) => secrets.every((secret) => !c.text.includes(secret))));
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
  const psyDir = join(media, 'factory-kits/psytrance');
  mkdirSync(psyDir, { recursive: true });
  const legacyKit = (title, changed) => JSON.stringify({ kit: 'psytrance', title, ...(changed ? { portal_changed: true } : {}), slots: { 0: { file: 'kick.wav', gain: 1 }, 3: { file: '03-clap.wav', gain: 1, sound: 'legacy clap', sources: ['made'] } } });
  writeFileSync(join(psyDir, 'kick.wav'), wav(10));
  writeFileSync(join(psyDir, '03-clap.wav'), wav(10));
  writeFileSync(join(psyDir, 'kit.json.factory'), legacyKit('Psytrance', false));
  writeFileSync(join(psyDir, 'kit.json'), legacyKit('Changed', true));
  const sanitized = (await three.call('kits.list')).find((k) => k.kit === 'psytrance');
  check('a legacy clap slot is hidden and removed from the kit and its factory copy', sanitized && sanitized.slots[3].file === '' && !readFileSync(join(psyDir, 'kit.json'), 'utf8').includes('clap') && !readFileSync(join(psyDir, 'kit.json.factory'), 'utf8').includes('clap') && !existsSync(join(psyDir, '03-clap.wav')), sanitized ? JSON.stringify(sanitized.slots[3]) : 'no kit');
  await three.call('kits.reset', { kit: 'psytrance' });
  const restored = (await three.call('kits.list')).find((k) => k.kit === 'psytrance');
  check('factory reset does not bring a legacy clap back', restored && restored.slots[3].file === '' && restored.changed === false && !existsSync(join(psyDir, '03-clap.wav')), JSON.stringify(restored));
  const namedClap = await three.call('ticket', { kind: 'sample', kit: 'edm', slot: 4, name: 'clap' });
  check('a sample named clap is refused', (await get(namedClap, { method: 'POST', body: wav(10), headers: { 'content-length': 64 } })).status === 400);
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
  await passwordChecks();
  await three.call('map.set', { text: 'controller Test|note 0 1 note 0 2 direct\n' });
  const backup = await three.call('backup.get');
  await three.call('map.set', { text: '' });
  await three.call('backup.set', backup);
  check('a backup restores the map', (await three.call('map.get')).startsWith('controller Test'));

  const frameOf = (browser) => {
    const bytes = new Uint8Array(910);
    for (const m of browser.binary) {
      if (m[0] === 0) bytes.set(m.subarray(1));
      if (m[0] === 1) for (let at = 1; at < m.length; at += 3 + m[at + 2]) bytes.set(m.subarray(at + 3, at + 3 + m[at + 2]), m[at] | m[at + 1] << 8);
    }
    return new DataView(bytes.buffer);
  };
  const wordsAt = (from, to) => Buffer.from(frameOf(three).buffer, from, to - from).toString().split('\0')[0];
  const levelsSeen = () => [440, 442].map((at) => Math.round(frameOf(three).getUint16(at, true) / 655.35));
  await three.call('view', { visible: false });
  three.binary.length = 0;
  await three.call('view', { visible: true, monitor: false });
  await pause(300);
  check('both inputs start in the middle', levelsSeen().join() === '50,50', levelsSeen().join());
  check('the frame names the scale and the chord of the keys', wordsAt(446, 466) === 'F# DORIAN' && wordsAt(466, 482) === 'DUB MINOR', wordsAt(446, 482));
  two.socket.send(new Uint8Array([4, 8, 0, 0]));
  three.socket.send(new Uint8Array([4, 9, 0, 64]));
  three.socket.send(new Uint8Array([4, 10, 0, 64]));
  await pause(300);
  check('a paired browser sets the level of input 2, an unpaired one sets nothing', levelsSeen().join() === '50,25', levelsSeen().join());

  const { counters } = await two.call('counters.get');
  check('the counters come from the instrument, each with its unit and its limit', counters.length > 5 && counters.find((c) => c.name === 'missed blocks')?.value === 3 && counters.some((c) => c.name === 'longest block' && c.value === 1900 && c.limit === 2667 && c.unit === 'us') && counters.some((c) => c.limit === null), JSON.stringify(counters));
  const idle = await two.call('selftest.get');
  check('before the first self test there is no result', idle.state === 'idle' && idle.parts.length === 0, JSON.stringify(idle));
  check('an unpaired browser sees the self test and starts, answers and stops nothing', (await Promise.all(['start', 'answer', 'stop'].map((what) => refused(two.call('selftest.' + what))))).every((e) => e.includes('pair')) && (await two.call('selftest.get')).state === 'idle');
  const tested = async (good, withinMs = 3000) => { let said; for (const from = performance.now(); performance.now() - from < withinMs;) { said = await three.call('selftest.get'); if (good(said)) return said; await pause(50); } return said; };
  const partOf = (said, name) => said.parts.find((p) => p.name === name) ?? {};
  await three.call('selftest.start');
  const refusedTest = await tested((said) => said.state === 'done');
  check('it does not begin while loops are there, and says so', refusedTest.state === 'done' && refusedTest.parts.every((p) => p.result === 'not tested' && p.found.includes('clear them')), JSON.stringify(refusedTest));
  const tapped = async (note) => { three.socket.send(new Uint8Array([3, 0x90, note, 100, 0x80, note, 0])); await pause(200); };
  await tapped(91);
  await three.call('selftest.start');
  const lights = await tested((said) => said.state === 'asks', 9000);
  check('it tests by itself what it can and then asks', lights.ask.endsWith('?') && ['clock', 'memory', 'link'].every((name) => partOf(lights, name).result === 'good'), JSON.stringify(lights));
  await three.call('selftest.answer', { heard: false });
  const pads = await tested((said) => /every pad/.test(said.ask));
  check('a no is a bad result and the test goes on', partOf(pads, 'lights').result === 'bad' && pads.state === 'asks', JSON.stringify(pads));
  await tapped(2);
  await three.call('selftest.answer', { heard: true });
  const pressed = await tested((said) => /every button/.test(said.ask));
  check('a pad that is asked for counts and starts no loop', partOf(pressed, 'pads').found?.startsWith('1 of 40') && (frameOf(three).getUint8(122) & 5) === 0, JSON.stringify(pressed));
  await three.call('selftest.stop');
  const stopped = await tested((said) => said.state === 'done');
  check('stop ends it and leaves the rest untested', partOf(stopped, 'sound').result === 'not tested' && partOf(stopped, 'clock').result === 'good', JSON.stringify(stopped));
  three.socket.send(new Uint8Array([3, 0x90, 98, 100, 0x90, 91, 100, 0x80, 91, 0, 0x80, 98, 0]));
  await pause(200);

  const isLoud = () => (frameOf(three).getUint32(56, true) >>> 18 & 1) === 1;
  const calm = isLoud();
  three.socket.send(new Uint8Array([4, 8, 255, 255]));
  await pause(400);
  const loud = isLoud();
  three.socket.send(new Uint8Array([4, 8, 0, 0]));
  await pause(250);
  const stillLoud = isLoud();
  await pause(800);
  check('a sound too loud for the output warns the page, half a second longer than it lasts, and not again', !calm && loud && stillLoud && !isLoud(), [calm, loud, stillLoud, isLoud()].join());

  await three.call('view', { visible: true, monitor: true });
  three.socket.send(new Uint8Array([3, 0x90, 98, 100]));
  await pause(300);
  check('the live view shows incoming MIDI', three.binary.some((m) => m[0] === 5 && m.length === 49));
  const heldBy = async (note) => {
    three.socket.send(new Uint8Array([3, 0x90, note, 100]));
    await pause(200);
    three.socket.send(new Uint8Array([4, 2, 255, 255]));
    await pause(200);
    const seen = frameOf(three);
    three.socket.send(new Uint8Array([3, 0x80, note, 0]));
    await pause(200);
    return { hold: seen.getUint8(514), there: seen.getUint8(515), now: seen.getUint16(108, true), rest: seen.getUint16(520, true), turned: seen.getUint8(532), pressed: seen.getUint8(482 + (note >> 3)) >> (note & 7) & 1, after: frameOf(three).getUint8(514) };
  };
  const liveHold = await heldBy(64), drumHold = await heldBy(66);
  check('a held button tells its hold, its dials, where a moved one is and where it rests', liveHold.hold === 0 && drumHold.hold === 1 && liveHold.there === 0xBF && liveHold.now === 65535 && liveHold.rest === 0 && liveHold.turned === 2 && liveHold.pressed === 1, JSON.stringify([liveHold, drumHold]));
  check('letting go ends the hold', liveHold.after === 255 && drumHold.after === 255);
  const press = async (type, note) => { three.socket.send(new Uint8Array([3, type, note, 100])); await pause(200); };
  const shelfSeen = () => [frameOf(three).getUint8(535), frameOf(three).getUint16(796, true), frameOf(three).getUint8(798), frameOf(three).getUint8(799)].join();
  const shelves = [shelfSeen()];
  await press(0x90, 64);
  shelves.push(shelfSeen());
  for (const note of [31, 35]) { await press(0x90, note); await press(0x80, note); }
  shelves.push(shelfSeen());
  await press(0x80, 64);
  shelves.push(shelfSeen());
  check('LIVE held shows the shelf, a family pad looks, a loop pad chooses, and letting go ends it', shelves.join(' ') === '255,0,255,255 0,65535,255,255 1,823,42,255 255,0,42,255', shelves.join(' '));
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
