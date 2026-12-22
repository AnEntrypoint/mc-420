#!/usr/bin/env node
const fs = require('fs');
const net = require('net');
const dgram = require('dgram');
const [out, secondsArg] = process.argv.slice(2);
const seconds = Number(secondsArg || 3600);
const host = '127.0.0.1';
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const now = () => Date.now();
const SHIFT = 0x62;
const CLEAR_ALL = 0x5b;
const INPUT2_PAD = 22;
const LOOPER_PADS = [2, 3, 4, 5];
fs.mkdirSync(out, { recursive: true });
const events = fs.createWriteStream(out + '/events.jsonl');
const tele = fs.createWriteStream(out + '/tele.jsonl');
function status() {
  return new Promise((resolve) => {
    const s = dgram.createSocket('udp4');
    const t = setTimeout(() => { s.close(); resolve(null); }, 1500);
    s.on('message', (m) => { clearTimeout(t); s.close(); try { resolve(JSON.parse(m)); } catch (e) { resolve(null); } });
    s.send('status', 4445, host);
  });
}
(async () => {
  const sock = await new Promise((resolve, reject) => {
    const c = net.connect({ host, port: 9401 }, () => { c.write(Buffer.from(process.env.PI_TOKEN ? process.env.PI_TOKEN + '\n' : '')); resolve(c); });
    c.setTimeout(10000);
    c.on('timeout', () => reject(new Error('tcp/9401 timed out')));
    c.on('error', reject);
  });
  const tx = (b, tag) => { events.write(JSON.stringify({ t: now(), tag, b }) + '\n'); sock.write(Buffer.from(b)); };
  const pad = async (n, tag) => { tx([0x90, n, 127], tag); await sleep(60); tx([0x80, n, 0], tag + '-off'); };
  const end = now() + seconds * 1000;
  let running = true;
  const poll = (async () => {
    while (running) {
      const t0 = now();
      const j = await status();
      if (j) tele.write(JSON.stringify({ t: t0, gate: j.playback_gate_samples, servo: j.servo_roundtrip_samples, alsa: j.alsa_roundtrip_samples, bias: j.latency_bias_samples, xruns: j.xruns, xc: j.xruns_capture, xp: j.xruns_playback, stalls: j.stalls, rec: j.input_recordable, play: j.loopers && j.loopers.play, pool: j.pool && j.pool.free, peak: j.audio_peak }) + '\n');
      await sleep(Math.max(0, 1000 - (now() - t0)));
    }
  })();
  await sleep(1500);
  const first = await status();
  if (first && first.input_recordable && first.input_recordable[1] === 1) { await pad(INPUT2_PAD, 'input2-passthrough'); await sleep(500); }
  let cycle = 0;
  while (now() < end - 40000) {
    cycle++;
    events.write(JSON.stringify({ t: now(), tag: 'cycle', cycle }) + '\n');
    for (const p of LOOPER_PADS) {
      await pad(p, 'arm' + p);
      await sleep(p === LOOPER_PADS[0] ? 3200 : 1700 + Math.random() * 1500);
      await pad(p, 'finish' + p);
      await sleep(2000);
    }
    tx([0x90, SHIFT, 127], 'shift');
    await sleep(1500);
    tx([0x80, SHIFT, 0], 'shift-off');
    await sleep(25000);
    if (cycle % 2 === 0) { await pad(CLEAR_ALL, 'clearall'); await sleep(3000); }
  }
  while (now() < end) await sleep(500);
  running = false;
  await poll;
  sock.end();
  events.end();
  tele.end();
  console.log('DRIVER_DONE cycles ' + cycle);
})().catch((e) => { console.error('DRIVER_FAIL ' + e.message); process.exit(1); });
