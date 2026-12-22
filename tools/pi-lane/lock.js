#!/usr/bin/env node
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');

const DEFAULT_LOCK = path.resolve(__dirname, '..', '..', '.gm', 'locks', 'mc-420-pi.lock');

function alive(pid) {
  try { process.kill(pid, 0); return true; } catch (e) { return e.code === 'EPERM'; }
}

function readLock(file) {
  try { return JSON.parse(fs.readFileSync(file, 'utf8')); } catch (e) { return null; }
}

function holderOf(file = DEFAULT_LOCK, now = Date.now()) {
  const held = readLock(file);
  if (!held) return null;
  const expired = held.until && now > held.until;
  const gone = held.pid && held.host === os.hostname() && !alive(held.pid);
  return expired || gone ? null : held;
}

function take(holder, minutes, { file = DEFAULT_LOCK, pid = process.pid } = {}) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  const record = { holder, pid: pid || null, host: os.hostname(), since: Date.now(), until: Date.now() + minutes * 60000 };
  for (let attempt = 0; attempt < 2; attempt++) {
    try {
      fs.writeFileSync(file, JSON.stringify(record) + '\n', { flag: 'wx' });
      return { ok: true, record };
    } catch (e) {
      if (e.code !== 'EEXIST') throw e;
      const current = holderOf(file);
      if (current) return { ok: false, holder: current };
      fs.rmSync(file, { force: true });
    }
  }
  return { ok: false, holder: readLock(file) };
}

function release(holder, { file = DEFAULT_LOCK } = {}) {
  const held = readLock(file);
  if (!held || held.holder !== holder) return false;
  fs.rmSync(file, { force: true });
  return true;
}

async function preempt(holder, minutes, { file = DEFAULT_LOCK, pid = null, waitSeconds = 60 } = {}) {
  const current = holderOf(file);
  if (current && current.holder !== holder) fs.writeFileSync(file + '.preempt', holder + '\n');
  const deadline = Date.now() + waitSeconds * 1000;
  for (;;) {
    const got = take(holder, minutes, { file, pid });
    if (got.ok || Date.now() > deadline) {
      fs.rmSync(file + '.preempt', { force: true });
      return got;
    }
    await new Promise((resolve) => setTimeout(resolve, 1000));
  }
}

module.exports = { DEFAULT_LOCK, holderOf, take, release, preempt };

if (require.main === module) {
  const [verb, holder, minutes] = process.argv.slice(2);
  const pidArg = process.argv.find((a) => a.startsWith('--pid='));
  const fileArg = process.argv.find((a) => a.startsWith('--file='));
  const file = fileArg ? path.resolve(fileArg.slice(7)) : DEFAULT_LOCK;
  if (verb === 'take' && holder) {
    const got = take(holder, Number(minutes || 120), { file, pid: pidArg ? Number(pidArg.slice(6)) : null });
    console.log(JSON.stringify(got));
    process.exit(got.ok ? 0 : 3);
  } else if (verb === 'preempt' && holder) {
    preempt(holder, Number(minutes || 120), { file, pid: pidArg ? Number(pidArg.slice(6)) : null }).then((got) => {
      console.log(JSON.stringify(got));
      process.exit(got.ok ? 0 : 3);
    });
  } else if (verb === 'release' && holder) {
    const released = release(holder, { file });
    console.log(JSON.stringify({ released }));
    process.exit(released ? 0 : 3);
  } else if (verb === 'show') {
    console.log(JSON.stringify({ file, holder: holderOf(file) }));
  } else {
    console.error('usage: node tools/pi-lane/lock.js take|preempt <holder> [minutes=120] [--pid=<pid that holds it>] | release <holder> | show  [--file=<lock>]');
    process.exit(2);
  }
}
