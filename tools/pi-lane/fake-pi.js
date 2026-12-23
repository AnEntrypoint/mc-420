'use strict';
const crypto = require('crypto');
const dgram = require('dgram');
const fs = require('fs');
const http = require('http');
const net = require('net');
const zlib = require('zlib');
const { spawn } = require('child_process');
const { coreLayout } = require('./device');

const MODELS = { pi3: 'Raspberry Pi 3 Model B Plus Rev 1.3', pi4: 'Raspberry Pi 4 Model B Rev 1.5', pi5: 'Raspberry Pi 5 Model B Rev 1.0' };
const ARM_MHZ = { pi3: { performance: 1400, powersave: 600 }, pi4: { performance: 1800, powersave: 600 }, pi5: { performance: 2400, powersave: 1500 } };
const CORE_MV = { performance: 880, powersave: 720 };
const AUDIO_CYCLES_MEAN = { performance: 9600, powersave: 9100 };

function listen(server, ...args) {
  return new Promise((resolve) => server.listen(0, '127.0.0.1', ...args, () => resolve(server.address().port)));
}

async function startFakePi({ board = 'pi5', servedHash, bootDelayMs = 200, cyclesP99 = 18240 }) {
  const pi = { board, servedHash, events: 0, xruns: 0, governor: 'performance', bootAt: Date.now() + bootDelayMs, loops: 0, playing: null, killed: [], installed: 0, restartAt: Infinity, onMidi: null, offline: false, silent: false, tokens: [], remoteToken: crypto.randomBytes(16).toString('hex') };
  const udp = dgram.createSocket('udp4');
  udp.on('message', (m, from) => {
    if (m.toString() !== 'status' || pi.offline || pi.silent) return;
    const status = {
      synth: { engaged: true, late: 0, shed: 0, load: 0.31 }, xruns: pi.xruns, xruns_capture: 0, xruns_playback: pi.xruns, skipped_frames: 0,
      core_busy: [0.1, 0.42, 0.2, 0.35], alsa_roundtrip_samples: 320, midi: { events: pi.events },
      loopers: { wraplen: Array.from({ length: 20 }, (_, i) => (i < pi.loops ? 96000 : 0)), play: 0, rec: 0 },
    };
    udp.send(JSON.stringify(status), from.port, from.address);
  });
  await new Promise((resolve) => udp.bind(0, '127.0.0.1', resolve));
  const tcp = net.createServer((socket) => {
    let pending = 0;
    let tokenLine = true;
    socket.on('data', (data) => {
      let d = data;
      if (tokenLine && d.length && d[0] < 0x80) {
        const end = d.indexOf(0x0a);
        pi.tokens.push(d.subarray(0, end < 0 ? d.length : end).toString());
        d = end < 0 ? Buffer.alloc(0) : d.subarray(end + 1);
      }
      tokenLine = false;
      pending += d.length;
      pi.events += Math.floor(pending / 3);
      pending %= 3;
      if (pi.onMidi && d.length) pi.onMidi();
    });
    socket.on('error', () => {});
  });
  const midiPort = await listen(tcp);
  pi.startPlaying = (eventsPerSecond) => { pi.playing = setInterval(() => { pi.events += Math.ceil(eventsPerSecond / 10); }, 100); };
  pi.stop = () => { clearInterval(pi.playing); udp.close(); tcp.close(); };
  pi.telemetryPort = udp.address().port;
  pi.midiPort = midiPort;
  pi.device = {
    model: async () => {
      if (pi.offline) throw new Error('connect ETIMEDOUT');
      return MODELS[pi.board] || 'Unknown board';
    },
    binarySha256: async () => {
      if (pi.offline) throw new Error('connect ETIMEDOUT');
      return Date.now() >= pi.bootAt ? pi.servedHash : 'f'.repeat(64);
    },
    aloopPid: async () => (Date.now() >= pi.restartAt ? 4243 : 4242),
    aloopConfig: async () => coreLayout({ rate: 48000, block: 64, homeFxCore: null, userFxCore: null }, 4),
    remoteToken: async () => pi.remoteToken,
    governor: async () => pi.governor,
    setGovernor: async (g) => { pi.governor = g; return g; },
    install: async () => { pi.installed++; },
    kill: async (pid) => { pi.killed.push(pid); },
    close: () => {},
    runHelper: (name, args, onLine) => new Promise((resolve) => {
      onLine('PID ' + (name === 'pmu-blocks' ? 5000 + pi.killed.length : 6000));
      const seconds = Number((args.find((a) => /^--seconds=/.test(a)) || '').slice(10) || args[0]);
      if (name === 'pmu-blocks') {
        const core = Number((args.find((a) => /^--core=/.test(a)) || '--core=1').slice(7));
        setTimeout(() => {
          const cyclesMean = AUDIO_CYCLES_MEAN[pi.governor] || AUDIO_CYCLES_MEAN.performance;
          onLine(JSON.stringify({ mode: 'switch', tid: core === 3 ? 4301 : 4300, comm: 'aloop', policy: 1, rt_priority: 95, pinned_core: core, seconds, rate: 48000, block: 64, per: 'block', values: seconds * 750, expected_blocks_per_s: 750, voluntary_per_s: 750, preempted_per_s: 0.4, intervals_per_block: 1, lost: 0, ipc: 0.82, blocks_per_s: 750, cycles_per_s: cyclesMean * 750, cycles: { p50: 9100, p99: core === 3 ? 30500 : cyclesP99, max: 41000, mean: cyclesMean }, instructions: { p50: 7400, p99: 15100, max: 33000, mean: 7900 }, l2_refills: { p50: 3, p99: 41, max: 160, mean: 6 } }));
          resolve({ code: 0 });
        }, 300);
        return;
      }
      let t = 0;
      const timer = setInterval(() => {
        t++;
        const clocks = ARM_MHZ[pi.board] || ARM_MHZ.pi4;
        if (t <= seconds) {
          onLine(JSON.stringify({ t, temp_c: 51.5 + t * 0.1, core_mv: CORE_MV[pi.governor] || CORE_MV.performance, arm_mhz: clocks[pi.governor] || clocks.performance, throttled: '0x0', int_s: 4100, cs_s: 9000, busy: [9, 41, 18, 33], ext5v_v: pi.board === 'pi5' ? 5.11 : null }));
          return;
        }
        clearInterval(timer);
        onLine(JSON.stringify({ total: true, seconds, int_s: 4100, cs_s: 9000 }));
        resolve({ code: 0 });
      }, 50);
    }),
  };
  return pi;
}

const DOS_DATE_1980_01_01 = 0x21;
const UNIX_EXECUTABLE = 0o100755;

function zipOf(entries) {
  const parts = [];
  const directory = [];
  let offset = 0;
  for (const [name, data] of entries) {
    const nameBytes = Buffer.from(name);
    const crc = zlib.crc32(data);
    const local = Buffer.alloc(30);
    local.writeUInt32LE(0x04034b50, 0);
    local.writeUInt16LE(20, 4);
    local.writeUInt16LE(DOS_DATE_1980_01_01, 12);
    local.writeUInt32LE(crc, 14);
    local.writeUInt32LE(data.length, 18);
    local.writeUInt32LE(data.length, 22);
    local.writeUInt16LE(nameBytes.length, 26);
    const central = Buffer.alloc(46);
    central.writeUInt32LE(0x02014b50, 0);
    central.writeUInt16LE(0x0314, 4);
    central.writeUInt16LE(20, 6);
    central.writeUInt16LE(DOS_DATE_1980_01_01, 14);
    central.writeUInt32LE(crc, 16);
    central.writeUInt32LE(data.length, 20);
    central.writeUInt32LE(data.length, 24);
    central.writeUInt16LE(nameBytes.length, 28);
    central.writeUInt32LE((UNIX_EXECUTABLE << 16) >>> 0, 38);
    central.writeUInt32LE(offset, 42);
    parts.push(local, nameBytes, data);
    directory.push(central, nameBytes);
    offset += local.length + nameBytes.length + data.length;
  }
  const directoryBytes = Buffer.concat(directory);
  const end = Buffer.alloc(22);
  end.writeUInt32LE(0x06054b50, 0);
  end.writeUInt16LE(entries.length, 8);
  end.writeUInt16LE(entries.length, 10);
  end.writeUInt32LE(directoryBytes.length, 12);
  end.writeUInt32LE(offset, 16);
  return Buffer.concat([...parts, directoryBytes, end]);
}

async function startFakeSsh({ password }) {
  const { Server, utils } = require('ssh2');
  const ok = utils.sftp.STATUS_CODE.OK;
  const ssh = { commands: [], logins: 0, refused: 0 };
  const server = new Server({ hostKeys: [utils.generateKeyPairSync('ed25519').private] }, (client) => {
    client.on('error', () => {});
    client.on('authentication', (ctx) => {
      if (ctx.method === 'password' && ctx.username === 'root' && ctx.password === password) { ssh.logins++; ctx.accept(); return; }
      if (ctx.method === 'password') ssh.refused++;
      ctx.reject(['password']);
    });
    client.on('ready', () => client.on('session', (acceptSession) => {
      const session = acceptSession();
      session.on('exec', (acceptExec, rejectExec, info) => {
        const stream = acceptExec();
        ssh.commands.push(info.command);
        const child = spawn('sh', ['-c', info.command], { stdio: ['ignore', 'pipe', 'pipe'] });
        child.stdout.on('data', (d) => stream.write(d));
        child.stderr.on('data', (d) => stream.stderr.write(d));
        child.on('close', (code) => { stream.exit(code === null ? 1 : code); stream.end(); });
        stream.on('close', () => child.kill('SIGTERM'));
      });
      session.on('sftp', (acceptSftp) => {
        const sftp = acceptSftp();
        const files = new Map();
        let next = 0;
        sftp.on('OPEN', (reqid, filename) => {
          const handle = Buffer.alloc(4);
          handle.writeUInt32BE(next++);
          files.set(handle.readUInt32BE(0), fs.openSync(filename, 'w'));
          sftp.handle(reqid, handle);
        });
        sftp.on('WRITE', (reqid, handle, offset, data) => {
          fs.writeSync(files.get(handle.readUInt32BE(0)), data, 0, data.length, offset);
          sftp.status(reqid, ok);
        });
        sftp.on('CLOSE', (reqid, handle) => {
          fs.closeSync(files.get(handle.readUInt32BE(0)));
          files.delete(handle.readUInt32BE(0));
          sftp.status(reqid, ok);
        });
      });
    }));
  });
  ssh.port = await listen(server);
  ssh.stop = () => server.close();
  return ssh;
}

async function startFakeGitHub({ token }) {
  const hub = { statuses: [], newest: null, servedCreated: {}, unauthorised: 0, artifacts: {}, downloads: 0, leakedToken: 0 };
  const server = http.createServer((req, res) => {
    let body = '';
    req.on('data', (d) => { body += d; });
    req.on('end', () => {
      const url = new URL(req.url, 'http://fake');
      const status = url.pathname.match(/^\/repos\/[^/]+\/[^/]+\/statuses\/([0-9a-f]{40})$/);
      const runs = url.pathname.match(/\/actions\/workflows\/([^/]+)\/runs$/);
      if (req.method === 'POST' && status) {
        if (req.headers.authorization !== 'Bearer ' + token) { hub.unauthorised++; res.writeHead(401).end('{"message":"Bad credentials"}'); return; }
        hub.statuses.push({ sha: status[1], ...JSON.parse(body) });
        res.writeHead(201, { 'Content-Type': 'application/json' }).end('{}');
      } else if (req.method === 'GET' && url.pathname.match(/\/actions\/runs\/7\/artifacts$/)) {
        const artifacts = Object.keys(hub.artifacts).map((name) => ({ name, expired: false, archive_download_url: 'http://127.0.0.1:' + hub.port + '/download/' + name }));
        res.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify({ artifacts }));
      } else if (req.method === 'GET' && url.pathname.startsWith('/download/')) {
        if (req.headers.authorization !== 'Bearer ' + token) { hub.unauthorised++; res.writeHead(401).end('{}'); return; }
        res.writeHead(302, { Location: 'http://127.0.0.1:' + hub.port + '/blob/' + url.pathname.slice(10) }).end();
      } else if (req.method === 'GET' && url.pathname.startsWith('/blob/') && hub.artifacts[url.pathname.slice(6)]) {
        if (req.headers.authorization) { hub.leakedToken++; res.writeHead(400).end('the signed URL takes no Authorization header'); return; }
        hub.downloads++;
        res.writeHead(200, { 'Content-Type': 'application/zip' }).end(hub.artifacts[url.pathname.slice(6)]);
      } else if (req.method === 'GET' && runs && runs[1] === 'pipeline.yml') {
        const sha = url.searchParams.get('head_sha') || hub.newest;
        const run = sha ? [{ id: 7, head_sha: sha, created_at: new Date(hub.servedCreated[sha] || Date.now()).toISOString() }] : [];
        res.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify({ workflow_runs: run }));
      } else {
        res.writeHead(404).end('{"message":"Not Found"}');
      }
    });
  });
  hub.port = await listen(server);
  hub.stop = () => server.close();
  return hub;
}

module.exports = { startFakePi, startFakeGitHub, startFakeSsh, zipOf };
