'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { wiredPortsWithoutLink } = require('../../tools/pi-window/keep-port-awake.cjs');

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'ports-'));
const port = (name, carrier, kinds) => {
  for (const kind of kinds) fs.mkdirSync(path.join(root, name, kind), { recursive: true });
  fs.mkdirSync(path.join(root, name), { recursive: true });
  fs.writeFileSync(path.join(root, name, 'carrier'), carrier + '\n');
};
port('eno1', 0, ['device']);
port('eno2', 1, ['device']);
port('wlan0', 0, ['device', 'phy80211']);
port('lo', 0, []);
try {
  assert.deepStrictEqual(wiredPortsWithoutLink(root), ['eno1']);
  console.log('keep-port-awake: only a wired port without a link is asked: PASS');
} finally {
  fs.rmSync(root, { recursive: true, force: true });
}
