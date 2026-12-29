'use strict';
const path = require('path');

const REMOTE_DIR = '/tmp/pi-lane';
const SAFE_ARGUMENT = /^[A-Za-z0-9=:._/-]+$/;

function defaultCoreLayout(cores) {
  if (cores >= 4) return { home: 1, user: 3 };
  if (cores === 3) return { home: 1, user: 2 };
  if (cores === 2) return { home: 1, user: 1 };
  return { home: 0, user: 0 };
}

function coreLayout(conf, cores) {
  const fallback = defaultCoreLayout(cores);
  const valid = (core) => Number.isInteger(core) && core >= 0 && core < cores;
  return { ...conf, homeFxCore: valid(conf.homeFxCore) ? conf.homeFxCore : fallback.home, userFxCore: valid(conf.userFxCore) ? conf.userFxCore : fallback.user };
}

function parseAloopConf(text) {
  const value = (key) => (text.match(new RegExp('^\\s*' + key + '\\s*=\\s*(\\S+)', 'm')) || [])[1];
  const number = (key, fallback) => (value(key) !== undefined && Number.isFinite(Number(value(key))) ? Number(value(key)) : fallback);
  return { rate: number('sample_rate', 48000), block: number('block_size', 64), homeFxCore: number('home_fx', null), userFxCore: number('user_fx', null) };
}

class SshDevice {
  constructor(cfg) {
    this.cfg = cfg;
    this.remoteDir = cfg.remoteDir || REMOTE_DIR;
    if (!SAFE_ARGUMENT.test(this.remoteDir)) throw new Error('remoteDir ' + this.remoteDir + ' is not a plain path');
    this.client = null;
  }

  connect() {
    const { Client } = require('ssh2');
    const { rootLogin } = require('../pi-window/pi-password');
    return new Promise((resolve, reject) => {
      const client = new Client();
      client.on('ready', () => { this.client = client; resolve(); });
      client.on('error', reject);
      client.connect({ host: this.cfg.piHost, port: this.cfg.sshPort, ...rootLogin(), readyTimeout: 20000, keepaliveInterval: 5000 });
    });
  }

  async tunnel(port) {
    await this.exec('true');
    const net = require('net');
    const open = new Set();
    const server = net.createServer((socket) => {
      open.add(socket);
      socket.on('error', () => {});
      socket.on('close', () => open.delete(socket));
      socket.setNoDelay(true);
      this.client.exec('nc 127.0.0.1 ' + Number(port), (err, stream) => {
        if (err) return socket.destroy();
        stream.on('error', () => socket.destroy());
        stream.stderr.resume();
        socket.on('close', () => stream.close());
        socket.pipe(stream).pipe(socket);
      });
    });
    await new Promise((resolve, reject) => { server.once('error', reject); server.listen(0, '127.0.0.1', resolve); });
    return { port: server.address().port, close: () => { server.close(); for (const socket of open) socket.destroy(); } };
  }

  close() {
    if (this.client) this.client.end();
    this.client = null;
  }

  async exec(command, { onLine, timeoutMs = 30000 } = {}) {
    if (!this.client) {
      await this.connect();
      const dropped = () => { this.client = null; };
      this.client.on('end', dropped);
      this.client.on('close', dropped);
    }
    return new Promise((resolve, reject) => {
      this.client.exec(command, (err, stream) => {
        if (err) return reject(err);
        let out = '';
        let pending = '';
        const timer = setTimeout(() => { stream.close(); reject(new Error('ssh command timed out after ' + timeoutMs + ' ms: ' + command.slice(0, 80))); }, timeoutMs);
        stream.on('data', (data) => {
          const text = data.toString('utf8');
          out += text;
          if (!onLine) return;
          pending += text;
          const lines = pending.split('\n');
          pending = lines.pop();
          lines.forEach(onLine);
        });
        stream.stderr.on('data', () => {});
        stream.on('close', (code) => {
          clearTimeout(timer);
          if (onLine && pending) onLine(pending);
          resolve({ code, out });
        });
      });
    });
  }

  async model() {
    return (await this.exec("tr -d '\\000' < /proc/device-tree/model")).out.trim();
  }

  async binarySha256() {
    const hash = (await this.exec('sha256sum /opt/aloop/aloop 2>/dev/null')).out.slice(0, 64);
    return /^[0-9a-f]{64}$/.test(hash) ? hash : null;
  }

  async aloopPid() {
    const pid = Number((await this.exec('pidof aloop')).out.trim().split(/\s+/)[0]);
    return pid > 0 ? pid : null;
  }

  async aloopConfig() {
    const conf = parseAloopConf((await this.exec('cat /etc/aloop.conf 2>/dev/null')).out);
    const started = (await this.exec("grep -h 'CPU core(s): audio on core' /var/log/aloop.log 2>/dev/null | tail -1")).out;
    const layout = started.match(/audio on core (\d+), user FX on core (\d+)/);
    if (layout) return { ...conf, homeFxCore: Number(layout[1]), userFxCore: Number(layout[2]) };
    return coreLayout(conf, Number((await this.exec('nproc')).out.trim()) || 1);
  }

  async remoteToken() {
    const read = "cat /run/aloop/remote-token 2>/dev/null || sed -n 's/^[[:space:]]*token[[:space:]]*=[[:space:]]*//p' /etc/aloop.conf | tail -n1";
    return (await this.exec(read)).out.trim() || null;
  }

  async governor() {
    return (await this.exec('cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null')).out.trim() || null;
  }

  async setGovernor(governor) {
    if (!/^[a-z]+$/.test(governor)) throw new Error('governor name ' + governor + ' is not plain lowercase');
    await this.exec('for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo ' + governor + ' > "$f"; done');
    return this.governor();
  }

  async install(helpersDir) {
    await this.exec('mkdir -p ' + this.remoteDir);
    const sftp = await new Promise((resolve, reject) => this.client.sftp((err, s) => (err ? reject(err) : resolve(s))));
    for (const name of ['power-sampler', 'pmu-blocks']) {
      await new Promise((resolve, reject) => sftp.fastPut(path.join(helpersDir, name), this.remoteDir + '/' + name, (err) => (err ? reject(err) : resolve())));
    }
    sftp.end();
    await this.exec('chmod 755 ' + this.remoteDir + '/power-sampler ' + this.remoteDir + '/pmu-blocks');
  }

  runHelper(name, args, onLine, timeoutMs) {
    if (!['power-sampler', 'pmu-blocks'].includes(name) || !args.every((a) => SAFE_ARGUMENT.test(a))) throw new Error('refusing helper command ' + name + ' ' + args.join(' '));
    const pin = 'if command -v taskset >/dev/null; then set -- taskset -c ' + this.cfg.helperCore + ' nice -n 5; else set -- nice -n 5; fi; echo PID $$; exec "$@" ';
    return this.exec("sh -c '" + pin + this.remoteDir + '/' + name + ' ' + args.join(' ') + "'", { onLine, timeoutMs });
  }

  async kill(pid) {
    if (Number.isInteger(pid) && pid > 1) await this.exec('kill ' + pid + ' 2>/dev/null');
  }
}

module.exports = { SshDevice, parseAloopConf, coreLayout, REMOTE_DIR };
