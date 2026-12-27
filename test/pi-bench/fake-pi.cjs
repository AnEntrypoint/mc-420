'use strict';
const dgram = require('dgram');
const fs = require('fs');
const net = require('net');
const { hostMs } = require('../../tools/audio/portal-page.cjs');
const { pressTimes } = require('../../tools/press-times.cjs');
const { servePage, FakeDials } = require('../borrowed-rig/page-server.cjs');

const HOST = process.env.BENCH_PI_HOST || '127.0.' + (1 + process.pid % 250) + '.43';
process.env.BENCH_PI_HOST = HOST;
const TOKEN = 'the-secret-token';
const LOOPS = 20;
const ERASE_MS = pressTimes.kLoopEraseMs;
const AUTOMATION = '0:7';
const loopOf = (note) => (note % 8 >= 2 && note % 8 <= 5 && note < 40 ? Math.floor(note / 8) * 4 + note % 8 - FIRST_LOOP : -1);
const SHIFT = 0x62, CLEAR = 0x5b, SYNTH = 69, FIRST_LOOP = 2, BLIP = 97;
const TRIP_MS = 9;
const START_STOP = 87;
const CLOCK_PLAYER_PEAK = 0.3;
const CLOCK_PORT_OPENS_AFTER_MS = 1500;
const FIRST_HIT_LATE_MS = 40;
const PHRASE_HITS = 8;
const PASSES_PLAYED = 40;
const LOUD_SUM = 400;
const COMMIT = 'c'.repeat(40);
const PHRASE_BEATS = 4;
const deviceUs = (at) => Math.round(at * 1000 + 5e6);

class FakePi {
  constructor(soundFile) {
    Object.assign(this, { soundFile, levelsKnown: true, sender: null, offlineUntil: 0, bootedAt: hostMs(), inputPeak: 0.002, masterPeak: 0.05, shed: 0, gaps: 0, heatWords: '51500 1800000 0x0', governorName: 'performance', wifiOn: false, xruns: 0, clips: 0, hanging: null, displayThreads: 1, pid: 100, files: new Map(), asked: [], brokenJournal: false, reopens: 0, helpersThere: false });
    this.fresh();
  }

  gain(input) { return 4 * this.levels[input] ** 2; }

  inputNow() { return this.clockPlays ? CLOCK_PLAYER_PEAK * this.gain(1) : this.inputPeak; }

  isCut() { return this.held.has('0:67') && this.held.has('0:81'); }

  turnsAnInput(value) {
    const input = this.held.has('0:22') ? 1 : this.held.has('0:14') ? 0 : -1;
    if (input < 0) return false;
    if (!this.turnedInput) { this.inputs[input] ^= 1; this.turnedInput = true; }
    const [level, last, now] = [this.levels[input], this.levelKnob / 127, value / 127];
    const next = this.levelKnob < 0 ? now : now > last ? level + (now - last) * (1 - level) / Math.max(1 - last, 1e-3) : level - (last - now) * level / Math.max(last, 1e-3);
    this.levelKnob = value;
    this.levels[input] = (level - 0.5) * (next - 0.5) < 0 ? 0.5 : next;
    if (this.clockPlays && this.levels[1] > 0.49) this.loudWhilePlaying = true;
    return true;
  }

  fresh() {
    Object.assign(this, { loops: new Map(), volumeEffects: new Map(), undo: null, recording: null, masterMs: 0, originAt: 0, inputs: [1, 1], levels: [0.5, 0.5], levelKnob: -1, turnedInput: false, lostPort: 0, synth: false, held: new Map(), shift: false, events: 0, injected: 0, startedAt: this.offlineUntil || hostMs(), dials: new FakeDials(), xruns: 0, reopens: 0, returned: 0, sockets: this.sockets || new Set(), pressedAt: 0, clockPlayer: 'with the first loop', clockPlays: false });
  }

  hum() { this.sound({ loops: [...this.loops.values()].some((sum) => sum > 0) && !this.chordsDead }); }

  sound(entry) { fs.appendFileSync(this.soundFile, JSON.stringify({ at: hostMs(), ...entry }) + '\n'); }

  message(a, note, velocity) {
    const now = hostMs();
    if ((a & 0xf0) === 0xb0 && this.held.has(AUTOMATION)) { for (const key of this.held.keys()) if (loopOf(Number(key.slice(2))) >= 0) this.volumeEffects.set(loopOf(Number(key.slice(2))), [note, velocity]); return; }
    if ((a & 0xf0) === 0xb0 && !this.turnsAnInput(velocity)) this.dials.turn(note, velocity);
    const down = (a & 0xf0) === 0x90 && velocity > 0;
    if ((a & 0xf0) > 0x90) return;
    const key = (a & 15) + ':' + note;
    if (down) this.held.set(key, { velocity, at: now }); else this.held.delete(key);
    if (a & 15) {
      if (!down) return;
      if (note === BLIP) this.sound({ on: now + TRIP_MS });
      return;
    }
    if (note === SHIFT) this.shift = down;
    this.dials.pad(note, down, this.shift);
    if (down && (note === 14 || note === 22)) this.turnedInput = false;
    if (down && note === 14) this.inputs[0] ^= 1;
    if (down && note === 22) this.inputs[1] ^= 1;
    if (down && note === SYNTH && this.shift) this.synth = this.dials.synthGesture(this.synth);
    if (down && note === CLEAR) {
      if (this.shift) { if (this.undo) this.loops = this.undo; this.undo = null; this.loudness(); this.hum(); }
      else { this.undo = this.loops; this.loops = new Map(); this.sound({ off: now }); this.hum(); }
    }
    if (down && note === START_STOP) {
      this.sound({ hitsOff: now });
      this.clockPlayer = this.clockPlayer === 'on the next bar' || this.clockPlays ? 'stopped' : 'on the next bar';
      this.clockPlays = false;
      if (this.clockPlayer === 'on the next bar') setTimeout(() => { this.clockPlays = this.clockPlayer === 'on the next bar'; }, 400);
    }
    const loop = loopOf(note);
    if (loop < 0 || this.held.has(AUTOMATION)) return;
    if (!down) {
      if (this.loops.has(loop) && this.settled && now - this.pressedAt >= ERASE_MS) { this.undo = new Map(this.loops); this.loops.delete(loop); this.sound({ off: now }); this.hum(); }
      return;
    }
    this.pressedAt = now;
    this.settled = this.loops.has(loop);
    if (this.settled) return;
    if (!this.recording) { this.recording = { loop, at: now, blips: [], sum: 0 }; for (const [k, h] of this.held) if (k.startsWith('1:')) this.recording.sum += h.velocity; return; }
    if (!this.loops.size && this.clockPlayer === 'with the first loop') this.clockPlays = this.clockEverHeard = true;
    if (!this.loops.size) { this.masterMs = now - this.recording.at; this.originAt = this.recording.at; if (this.clockPlays) this.hits(now); }
    for (const blip of this.recording.blips) for (let turn = 1; turn < 40; turn++) this.sound({ on: blip + TRIP_MS + turn * this.masterMs });
    this.loops.set(loop, this.recording.sum);
    this.hum();
    this.recording = null;
  }

  hits(from) {
    for (let k = 0; k < PASSES_PLAYED * PHRASE_HITS; k++) this.sound({ hit: from + TRIP_MS + k * this.masterMs / PHRASE_HITS + (k ? 0 : FIRST_HIT_LATE_MS), gain: this.gain(1) });
  }

  loudness() { if ([...this.loops.values()].reduce((a, b) => a + b, 0) >= LOUD_SUM) this.clips += 30; }

  status() {
    const bits = (loops) => [...loops].reduce((set, l) => set | (1 << l), 0);
    const up = hostMs() - this.startedAt;
    return {
      build: { id: 'b', commit: COMMIT }, xruns: this.xruns, xruns_capture: 0, xruns_playback: this.xruns, skipped_frames: 0, usb_recording: true, usb_rec_overruns: 0,
      instrument_playback: 'hw:A4,0', audio_device: { stall_reopens: this.reopens, reprimes: 1 }, alsa_roundtrip_samples: 137, round_trip_hold: { silent_gaps: this.gaps, last_gap: { audio_samples: 1, longest_interval_us: 2700 }, target_samples: 140, late_blocks: { over_us: [1600, 1900, 2050, 2300, 3000, 4000], count: [9, 4, 1, 0, 0, 0], lowest_queue_of_the_minute: 30 } },
      knee: { played_samples: Math.round(up * 48), master_would_clip: this.clips }, pool: { exhausted: 0, loops_returned: this.returned, active_loopers: this.loops.size },
      audio_peak: { in: this.inputNow(), master: this.isCut() ? 0.001 : this.masterPeak }, input_recordable: [...this.inputs], ...(this.levelsKnown ? { input_levels: this.levels.map((v) => Number(v.toFixed(3))) } : {}), input_peaks: [0.001, this.inputNow()], synth: { engaged: this.synth, late: 0, shed: this.shed, voices: [...this.held.keys()].filter((k) => k.startsWith('1:')).length, inline: false, probe_p999_us: 1, inline_fallbacks: 0, blocks_ahead: 2, least_spare_us: 400, notes_held_back: 0 },
      midi: { events: this.events, injected: this.injected }, play: { notes: 0 }, performance_save: { state: 'idle' }, link: { bpm: 120, peers: 0 }, ble_midi: { radio: 'idle', links: 0 },
      recorded_beats: this.loops.size ? PHRASE_HITS : 0, midi_clock: { outputs: up > CLOCK_PORT_OPENS_AFTER_MS ? 1 : 0, ticks: Math.floor(up * 48 / 1000), restarts: 1, plays: this.clockPlays, start_late_us: 24300 + (this.lateStart || 0) }, master_len_samples: this.masterMs * 48,
      loopers: { rec: this.recording ? 1 << this.recording.loop : 0, play: bits(this.loops.keys()), content: bits(this.loops.keys()), stateflags: Array(LOOPS).fill(0), wraplen: Array.from({ length: 20 }, (_, l) => (this.loops.has(l) ? Math.max(1, this.masterMs * 48) : 1)), writeidx: Array(LOOPS).fill(0) },
      sample_clock: { audio_samples: Math.round(up * 48), arm_lead_samples: 3, arm_leads_clamped: 0 },
    };
  }

  async open() {
    const pi = this;
    this.portal = await servePage(HOST, { dials: () => pi.dials, fill: (frame) => pi.fillFrame(frame), deviceUs: () => deviceUs(hostMs()) });
    process.env.PI_PAGE_PORT = String(this.portal.port);
    this.telemetry = dgram.createSocket('udp4');
    this.telemetry.on('message', (_, from) => { if (hostMs() > this.offlineUntil) this.telemetry.send(JSON.stringify(this.status()), from.port, from.address); });
    this.remote = dgram.createSocket('udp4');
    this.remote.on('message', (m) => { if (m.toString() === 'REBOOT:' + TOKEN) { this.bootedAt = hostMs(); this.levelsKnown = true; this.restart(2500); } });
    this.inject = net.createServer((socket) => {
      if (this.sender) this.sender.destroy();
      this.sender = socket;
      this.dials.connected();
      this.levelKnob = -1;
      let rest = Buffer.alloc(0);
      let named = false;
      socket.on('error', () => {});
      socket.on('data', (d) => {
        if (socket.remotePort === this.lostPort) return;
        rest = Buffer.concat([rest, d]);
        if (!named) { const end = rest.indexOf(10); if (end < 0) return; this.asked.push('token ' + (rest.subarray(0, end).toString() === TOKEN)); rest = rest.subarray(end + 1); named = true; }
        for (; rest.length >= 3; rest = rest.subarray(3)) { this.events++; this.injected++; if (this.recording && (rest[0] & 15) && (rest[0] & 0xf0) === 0x90) { if (rest[1] === BLIP) this.recording.blips.push(hostMs()); else this.recording.sum += rest[2]; } this.message(rest[0], rest[1], rest[2]); }
      });
    });
    await Promise.all([new Promise((r) => this.telemetry.bind(4445, HOST, r)), new Promise((r) => this.remote.bind(4446, HOST, r)), new Promise((r) => this.inject.listen(9401, HOST, r))]);
  }

  restart(offMs, keepLoops = null) {
    this.offlineUntil = hostMs() + offMs;
    this.fresh();
    this.pid++;
    this.sound({ loops: false });
    if (keepLoops) Object.assign(this, keepLoops);
  }

  played() { this.events++; }

  threads(when, wakeups, ticks) { return { from: ['7 100 10 10 5000'], to: ['7 ' + (100 + wakeups) + ' ' + (10 + ticks) + ' 10 9000'] }[when]; }

  parts(name, args) {
    const seconds = Number(args[0]);
    const now = (hostMs() - this.bootedAt) / 1000 + 20;
    switch (name) {
      case 'identity': return { sha: 'a'.repeat(64), record: JSON.stringify({ commit: COMMIT }), kernel: '6.12.123-aloop-rt', version: 'SMP PREEMPT_RT', root: 'prebuilt http://x/aloop-root.sqfs', pid: String(this.pid), firstAudio: '16.618', firmwareFailures: '0', crashed: '0' };
      case 'devices': return { usbCards: '3', midiPorts: '2', wifiDriver: '1', bluetooth: '1', dri: '2', screens: '0', displayLine: '' };
      case 'irq': return { isolated: '1,3', all: { thread: ['irq/30-xhci_hcd 90 1 0,2'] } };
      case 'firewall': return { ssh: '1', reboot: '1', token: 'present' };
      case 'wakes': {
        if (args[1] === 'aloop-portal') return { pages: '0', after: seconds, all: { from: this.threads('from'), to: this.threads('to', this.portal.pages.size ? 93 : 0, this.portal.pages.size ? 1 : 0) } };
        return { after: seconds, all: this.displayThreads ? { from: this.threads('from'), to: this.threads('to', seconds * 2, 0) } : {} };
      }
      case 'wifi': return { role: this.wifiOn ? 'host' : 'off', type: this.wifiOn ? 'AP' : '', stations: '0' };
      case 'wifi_wake': this.wifiOn = true; return {};
      case 'signal_aloop': {
        const pidBefore = String(this.pid);
        const keep = args[0] === 'KILL' && !this.brokenJournal ? { loops: this.loops, returned: this.loops.size, masterMs: this.masterMs } : null;
        this.restart(300, keep);
        return { pidBefore, pidAfter: String(this.pid), from: String(now), pidAt: String(now + 0.3), audioAt: String(now + 0.4) };
      }
      case 'service_stop': this.restart(500); return { from: String(now), running: '0', pool: '0', stillUp: String(now + seconds) };
      case 'heat': return { all: { s: Array.from({ length: seconds + 1 }, (_, k) => [100 + k, this.heatWords, 40 + k * (this.dials.value[2][0] > 0.9 ? 62 : 20), 40 + k * 10].join(' ')) } };
      case 'sender_lost':
        this.lostPort = Number(args[0]);
        if (!this.neverLetsGo) setTimeout(() => this.held.clear(), 3000);
        return { lostAt: String(now), letGoAt: String(now + (this.neverLetsGo ? NaN : 3)), after: 3.2 };
      case 'replug': this.reopens++; return { back: '1' };
      case 'cable': this.cableOut = seconds; this.offlineUntil = hostMs() + seconds * 1000; return {};
      case 'power_cut': this.bootedAt = hostMs(); this.restart(1500); return {};
      case 'helpers_gone': this.helpersThere = false; return {};
      default: return {};
    }
  }

  shell() {
    const answer = async (name, args = []) => {
      this.asked.push(name);
      if (this.hanging === name) await new Promise(() => {});
      const said = this.parts(name, args);
      if (said.after) await new Promise((r) => setTimeout(r, said.after * 1000));
      return { done: '1', all: {}, ...said };
    };
    return {
      ask: answer,
      start: async (name, args) => { if (name !== 'governor_later') this.files.set(name, await answer(name, args)); return name; },
      read: async (name) => this.files.get(name) || {},
      forget: async (name) => { this.files.delete(name); },
      token: async () => TOKEN,
      kill: async () => {},
      governor: async () => this.governorName,
      setGovernor: async (name) => { this.governorName = name; return name; },
      install: async () => { this.helpersThere = true; },
      helper: async (name, args, onLine) => {
        const slow = this.governorName === 'powersave';
        await new Promise((r) => setTimeout(r, 300));
        if (name === 'power-sampler') onLine(JSON.stringify({ arm_mhz: slow ? 600 : 1500, throttled: '0x0' }));
        else onLine(JSON.stringify({ mode: 'switch', blocks_per_s: 750, cycles_per_s: slow ? 9e7 : 11e7, cycles: { mean: 145909, p99: 306222 }, instructions: { mean: 115345 } }));
      },
      close: () => {},
    };
  }

  fillFrame(frame) {
    frame.writeFloatLE(2652, 52);
    if (!this.masterMs) return;
    frame.writeBigInt64LE(BigInt(deviceUs(this.originAt + TRIP_MS)), 16);
    frame.writeDoubleLE(8, 24);
    frame.writeDoubleLE(PHRASE_BEATS * 60000 / this.masterMs, 32);
    frame.writeDoubleLE(8, 40);
    frame.writeFloatLE(PHRASE_BEATS, 48);
  }

  close() { this.telemetry.close(); this.remote.close(); this.inject.close(); this.portal.close(); }
}

module.exports = { FakePi, HOST, TOKEN };
