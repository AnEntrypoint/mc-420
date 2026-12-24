import { wire, call, on } from './wire.js';
import { clock } from './clock.js';
import { frame, pace, setTrim } from './link.js';
import { eachDraw, touch, setInputLevel } from './surface.js';
import { BLOCKS } from './blocks.js';
import { deviceChecks } from './selftest.js';
import { el, setText, setFlag } from './dom.js';

const meter = (label) => {
  const bar = el('i'), value = el('span.value'), node = el('div.meter', {}, el('span', {}, label), el('div.meter-track', {}, bar), value);
  let shown = -1;
  node.show = (v, text) => { const at = Math.max(0, Math.min(1, v)); if (Math.abs(at - shown) > 0.004) { shown = at; bar.style.transform = 'scaleX(' + at.toFixed(3) + ')'; } setText(value, text); };
  return node;
};
const fact = (label) => { const value = el('dd'), node = el('div.fact', {}, el('dt', {}, label), value); node.show = (text, mood = '') => { setText(value, text); setFlag(node, 'mood', mood); }; return node; };
const decibels = (unit) => (unit <= 0 ? 'silent' : Math.round(unit * 60 - 60) + ' dB');
const middle = (list) => (list.length ? [...list].sort((a, b) => a - b)[list.length >> 1] : null);
const spread = (list, part) => (list.length ? [...list].map(Math.abs).sort((a, b) => a - b)[Math.min(list.length - 1, Math.floor(list.length * part))] : null);

const UNITY = 100, CATCHES_UNITY = 3;
const levelText = (v) => { const db = 40 * Math.log10(v * 2); return v <= 0 ? 'Off' : (db > 0.05 ? '+' : '') + (Math.abs(db) < 0.05 ? '0' : db.toFixed(1)) + ' dB'; };
const inputLevel = (input) => {
  const bar = meter('Input ' + (input + 1)), text = el('span.value');
  let mineUntil = 0, before = UNITY;
  const far = (at) => Math.abs(at - UNITY) >= CATCHES_UNITY;
  const show = (v) => { before = +level.value; setText(text, levelText(v)); level.setAttribute('aria-valuetext', levelText(v)); };
  const put = (v) => { if (setInputLevel(input, v)) { mineUntil = performance.now() + 500; show(v); } else mineUntil = 0; };
  const level = el('input', { type: 'range', min: 0, max: UNITY * 2, step: 1, value: UNITY, ariaLabel: 'Level of input ' + (input + 1), oninput: () => { if (far(before) && !far(+level.value)) level.value = UNITY; put(level.value / (UNITY * 2)); }, ondblclick: () => { level.value = UNITY; put(0.5); } });
  const node = el('div.input-level', {}, bar, el('span.slider', {}, level, text));
  node.show = () => {
    bar.show(frame.inputPeak(input), decibels(frame.inputPeak(input)));
    if (performance.now() < mineUntil) return;
    level.value = Math.round(frame.inputDial(input) * UNITY * 2);
    show(level.value / (UNITY * 2));
  };
  return node;
};

export function statusView() {
  const beat = BLOCKS.beat.build(), checks = deviceChecks();
  const inputs = [inputLevel(0), inputLevel(1)], levels = { out: meter('Cue'), master: meter('Audience') };
  const cores = Array.from({ length: 4 }, (_, i) => meter('Core ' + (i + 1)));
  const loopRoom = meter('Loop memory'), synth = meter('Synth');
  const facts = { sound: fact('Sound'), delay: fact('Sound delay'), drops: fact('Dropouts'), sync: fact('Ableton Link'), wifi: fact('Wi-Fi'), usb: fact('USB recording'), controllers: fact('Controllers'), ble: fact('Bluetooth keyboard'), device: fact('Interface') };
  const page = { trip: fact('Wi-Fi round trip'), clockDoubt: fact('Clock agreement'), beats: fact('Beat on this screen'), press: fact('Press to light'), traffic: fact('Data used by this page') };
  const trim = el('input', { type: 'range', min: -60, max: 60, step: 1, value: pace.trimMs, ariaLabel: 'Move the beat on this screen', oninput: () => { setTrim(+trim.value); setText(trimText, trim.value + ' ms'); } }), trimText = el('span.value', {}, pace.trimMs + ' ms');
  let base = null, since = performance.now(), from = wire.bytesIn;

  function show() {
    if (!frame.arrived) return;
    inputs.forEach((i) => i.show());
    levels.out.show(frame.outPeak(), decibels(frame.outPeak()));
    levels.master.show(frame.masterPeak(), decibels(frame.masterPeak()));
    cores.forEach((c, i) => c.show(frame.core(i) / 100, frame.core(i) + '%'));
    loopRoom.show(1 - frame.poolFree() / 100, frame.poolFree() + '% free');
    synth.show(frame.synthLoad(), frame.flag('synthEngaged') ? frame.synthVoices() + ' notes' : 'off');
    base ??= { xruns: frame.xruns(), skipped: frame.skipped() };
    const recent = frame.xruns() - base.xruns;
    facts.sound.show(wire.online ? 'Running at ' + frame.sampleRate() / 1000 + ' kHz' : 'Not answering', wire.online ? 'good' : 'bad');
    facts.delay.show(frame.roundTripMs().toFixed(1) + ' ms in to out');
    facts.drops.show(recent ? recent + ' since you opened this page' : 'None since you opened this page', recent ? 'bad' : 'good');
    facts.sync.show(frame.linkPeers() ? 'In time with ' + frame.linkPeers() + (frame.linkPeers() === 1 ? ' other' : ' others') : 'Nobody else is playing');
    facts.usb.show(frame.flag('usbRecording') ? 'Recording' : 'Not recording');
    facts.controllers.show(frame.controllers() ? frame.controllers() + ' connected' : 'None connected', frame.controllers() ? '' : 'warn');
    facts.ble.hidden = frame.bleRadio() < 1;
    facts.ble.show(frame.bleLinks() ? frame.bleName() || 'Connected' : 'None connected');
  }
  async function detail() {
    if (document.visibilityState !== 'visible') return;
    const s = await call('status');
    facts.wifi.show({ ap: 'This device is the access point', sta: 'Joined another device', off: 'Off' }[s.wifi] ?? String(s.wifi ?? 'Unknown'));
    facts.device.show(s.instrument_shape ? [...new Set([s.instrument_capture, s.instrument_playback])].filter(Boolean).join(', ') || s.instrument_shape : 'Unknown');
  }
  function thisPage() {
    const now = performance.now(), trip = clock.tripMs(), doubt = clock.doubtMs();
    page.trip.show(trip === null ? 'Measuring' : trip.toFixed(1) + ' ms');
    page.clockDoubt.show(doubt === null ? 'Measuring' : 'within ' + doubt.toFixed(1) + ' ms');
    page.beats.show(pace.errors.length < 4 ? 'Measuring' : 'within ' + spread(pace.errors, 0.95).toFixed(1) + ' ms at ' + Math.round(1000 / pace.frameMs) + ' frames a second');
    page.press.show(touch.echoes.length ? middle(touch.echoes).toFixed(0) + ' ms' : 'Press a pad on the Play page to measure');
    page.traffic.show(((wire.bytesIn - from) / Math.max(0.5, (now - since) / 1000) / 1000).toFixed(1) + ' kB a second');
    since = now;
    from = wire.bytesIn;
  }
  const timers = [setInterval(() => detail().catch(() => null), 2000), setInterval(thisPage, 1000)];
  const stops = [on('frame', () => { show(); beat.frame(); }), on('sound', show), eachDraw(beat.draw), on('access', () => detail().catch(() => null)), () => timers.forEach(clearInterval), checks.stop];
  show();
  thisPage();
  detail().catch(() => null);
  return {
    node: el('section.page.status', {},
      el('div.status-beat', {}, beat.node),
      el('div.columns', {},
        el('section', {}, el('h2', {}, 'Levels'), inputs, Object.values(levels)),
        el('section', {}, el('h2', {}, 'Instrument'), el('dl', {}, Object.values(facts))),
        el('section', {}, el('h2', {}, 'Load'), cores, loopRoom, synth),
        checks.nodes,
        el('section', {}, el('h2', {}, 'This page'), el('dl', {}, Object.values(page)), el('label.stacked', {}, 'Move the beat on this screen', el('span.slider', {}, trim, trimText)), el('p.hint', {}, 'If the beat here looks early or late against what you hear, move it until they meet.')))),
    stop: () => stops.forEach((s) => s()),
  };
}
