'use strict';
const fs = require('fs');
const { SshDevice } = require('./device');

async function deviceToken(cfg, device) {
  if (cfg.rebootTokenFile) return fs.existsSync(cfg.rebootTokenFile) ? fs.readFileSync(cfg.rebootTokenFile, 'utf8').trim() || null : null;
  if (process.env.PI_TOKEN) return process.env.PI_TOKEN;
  return device.remoteToken().catch(() => null);
}

async function runWithDeviceToken(argv) {
  const split = argv.indexOf('--');
  const host = (argv.find((a) => a.startsWith('--host=')) || '').slice(7);
  if (split < 0 || !host || split === argv.length - 1) {
    console.error('usage: node tools/pi-lane/device-token.js --host=<ip> [--ssh-port=22] -- <command...>');
    return 2;
  }
  const sshPort = Number((argv.slice(0, split).find((a) => a.startsWith('--ssh-port=')) || '--ssh-port=22').slice(11));
  const device = new SshDevice({ piHost: host, sshPort });
  const token = await deviceToken({}, device);
  device.close();
  if (!token) {
    console.error('the MC-420 at ' + host + ' has no remote token to read');
    return 1;
  }
  const [command, ...args] = argv.slice(split + 1);
  const { spawnSync } = require('child_process');
  const run = spawnSync(command, args, { stdio: 'inherit', env: { ...process.env, PI_HOST: process.env.PI_HOST || host, PI_TOKEN: token } });
  return run.status === null ? 1 : run.status;
}

module.exports = { deviceToken };

if (require.main === module) runWithDeviceToken(process.argv.slice(2)).then((code) => { process.exitCode = code; }, (e) => { console.error(e.message); process.exitCode = 1; });
