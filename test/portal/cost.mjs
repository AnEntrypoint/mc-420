import { readFileSync } from 'node:fs';

const [port, pid, seconds = '10', counts = '0,1,4'] = process.argv.slice(2);
if (!pid) { console.error('usage: node test/portal/cost.mjs <port> <server pid> [seconds] [clients,clients]'); process.exit(2); }
const pause = (ms) => new Promise((done) => setTimeout(done, ms));
const usage = () => {
  const stat = readFileSync('/proc/' + pid + '/stat', 'utf8').split(') ')[1].split(' ');
  return { cpuMs: (Number(stat[11]) + Number(stat[12])) * 10, wakeups: Number(/^voluntary_ctxt_switches:\s+(\d+)/m.exec(readFileSync('/proc/' + pid + '/status', 'utf8'))[1]) };
};
for (const count of counts.split(',').map(Number)) {
  const got = { messages: 0, bytes: 0 };
  const sockets = await Promise.all(Array.from({ length: count }, () => new Promise((done, fail) => {
    const socket = new WebSocket('ws://127.0.0.1:' + port + '/ws', { headers: { Origin: 'http://127.0.0.1:' + port } });
    socket.binaryType = 'arraybuffer';
    socket.onmessage = ({ data }) => { if (typeof data !== 'string') { got.messages++; got.bytes += data.byteLength + (data.byteLength > 125 ? 4 : 2); } };
    socket.onopen = () => { socket.send('{"id":1,"m":"view","p":{"visible":true}}'); done(socket); };
    socket.onerror = fail;
  })));
  await pause(1500);
  const from = usage();
  got.messages = got.bytes = 0;
  await pause(seconds * 1000);
  const to = usage();
  for (const socket of sockets) socket.close();
  await pause(500);
  const each = Math.max(1, count);
  console.log(count + ' clients: ' + ((to.wakeups - from.wakeups) / seconds).toFixed(1) + ' wakeups/s, ' + ((to.cpuMs - from.cpuMs) / seconds / 10).toFixed(2) + ' % of a core, ' + (got.messages / each / seconds).toFixed(1) + ' messages/s and ' + (got.bytes / each / seconds).toFixed(0) + ' bytes/s each');
}
