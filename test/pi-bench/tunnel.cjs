'use strict';
const assert = require('assert');
const net = require('net');
const { PassThrough, Duplex } = require('stream');
const { SshDevice } = require('../../tools/pi-lane/device.js');

const asked = [];
function channelTo() {
  const channel = new Duplex({ read() {}, write(chunk, _, done) { channel.push('echo ' + chunk); done(); } });
  channel.stderr = new PassThrough();
  channel.close = () => channel.push(null);
  return channel;
}

(async () => {
  const device = Object.create(SshDevice.prototype);
  device.exec = async () => {};
  device.client = { exec: (command, answer) => { asked.push(command); answer(null, channelTo()); }, forwardOut: () => { throw new Error('the server forwards nothing'); } };
  const door = await device.tunnel(9402);
  const socket = net.connect(door.port, '127.0.0.1');
  const said = await new Promise((resolve, reject) => { socket.on('error', reject); socket.once('data', (d) => resolve(String(d))); socket.write('token\n'); });
  socket.destroy();
  door.close();
  assert.strictEqual(said, 'echo token\n');
  assert.deepStrictEqual(asked, ['nc 127.0.0.1 9402']);
  console.log('tunnel: a port on the MC-420 is reached through a command there: PASS');
})().catch((e) => { console.error(e.message); process.exit(1); });
