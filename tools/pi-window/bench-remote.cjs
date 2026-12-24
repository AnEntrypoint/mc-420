'use strict';
const fs = require('fs');
const path = require('path');

const SCRIPT = fs.readFileSync(path.join(__dirname, 'bench-remote.sh'), 'utf8');
const SAFE_ARGUMENT = /^[A-Za-z0-9:.,_/-]*$/;

function commandFor(name, args = []) {
  const words = [name, ...args].map(String);
  if (!words.every((w) => SAFE_ARGUMENT.test(w))) throw new Error('refusing an argument for ' + name);
  if (!new RegExp('^' + name + '\\(\\)', 'm').test(SCRIPT)) throw new Error('no remote part ' + name);
  return "sh -c '" + SCRIPT.replace(/'/g, "'\\''") + "' bench " + words.map((w) => "'" + w + "'").join(' ');
}

function parse(text) {
  const values = { all: {} };
  for (const line of String(text).split('\n')) {
    const cut = line.indexOf('=');
    if (cut < 1) continue;
    const key = line.slice(0, cut);
    values[key] = line.slice(cut + 1).trim();
    (values.all[key] = values.all[key] || []).push(values[key]);
  }
  return values;
}

class PiShell {
  constructor(device) { this.device = device; }

  async ask(name, args = [], timeoutMs = 30000) {
    return parse((await this.device.exec(commandFor(name, args), { timeoutMs })).out);
  }

  async start(name, args = []) {
    const file = '/tmp/bench-' + name + '.out';
    await this.device.exec('rm -f ' + file + '; setsid ' + commandFor(name, args) + ' > ' + file + ' 2>&1 < /dev/null & echo started', { timeoutMs: 15000 });
    return file;
  }

  async read(file) { return parse((await this.device.exec('cat ' + file, { timeoutMs: 15000 })).out); }
  async forget(file) { await this.device.exec('rm -f ' + file, { timeoutMs: 15000 }); }
  token() { return this.device.remoteToken(); }
  tunnel(port) { return this.device.tunnel(port); }
  governor() { return this.device.governor(); }
  setGovernor(name) { return this.device.setGovernor(name); }
  install(dir) { return this.device.install(dir); }
  helper(name, args, onLine, timeoutMs) { return this.device.runHelper(name, args, onLine, timeoutMs); }
  kill(pid) { return this.device.kill(pid); }
  close() { this.device.close(); }
}

module.exports = { commandFor, parse, PiShell };