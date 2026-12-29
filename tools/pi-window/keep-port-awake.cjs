'use strict';
const { execFile } = require('child_process');
const fs = require('fs');
const path = require('path');

const LOOK_EVERY_MS = 3000;

function wiredPortsWithoutLink(sysNet) {
  let names = [];
  try { names = fs.readdirSync(sysNet); } catch { return []; }
  return names.filter((name) => {
    const port = path.join(sysNet, name);
    if (!fs.existsSync(path.join(port, 'device')) || fs.existsSync(path.join(port, 'phy80211'))) return false;
    try { return fs.readFileSync(path.join(port, 'carrier'), 'utf8').trim() !== '1'; } catch { return true; }
  });
}

function askForTheLink(name, ethtool) {
  execFile(ethtool, [name], () => {});
}

function start({ sysNet = '/sys/class/net', ethtool = fs.existsSync('/usr/sbin/ethtool') ? '/usr/sbin/ethtool' : 'ethtool', everyMs = LOOK_EVERY_MS } = {}) {
  const look = () => wiredPortsWithoutLink(sysNet).forEach((name) => askForTheLink(name, ethtool));
  look();
  const timer = setInterval(look, everyMs);
  timer.unref();
  return () => clearInterval(timer);
}

module.exports = { start, wiredPortsWithoutLink };
