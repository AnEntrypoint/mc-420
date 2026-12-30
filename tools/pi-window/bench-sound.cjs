'use strict';
const fs = require('fs');
const path = require('path');

const WAV_HEADER_BYTES = 44;
const FRAME_BYTES = 8;
const ENVELOPE_MS = 3;
const STEP = 12;
const RISE = 0.25;
const REST_MS = 150;
const LEAST_OVER_FLOOR = 6;

const noteHz = (note) => 440 * 2 ** ((note - 69) / 12);

function sorted(values) { return [...values].sort((a, b) => a - b); }
function quantile(values, q) { const s = sorted(values); return s.length ? s[Math.min(s.length - 1, Math.floor(q * s.length))] : NaN; }

function envelopeOf(samples, rate, hz) {
  const width = Math.round(rate * ENVELOPE_MS / 1000);
  const re = new Float64Array(samples.length + 1);
  const im = new Float64Array(samples.length + 1);
  for (let i = 0; i < samples.length; i++) {
    const angle = 2 * Math.PI * hz * i / rate;
    re[i + 1] = re[i] + samples[i] * Math.cos(angle);
    im[i + 1] = im[i] + samples[i] * Math.sin(angle);
  }
  const out = new Float64Array(Math.max(0, Math.floor((samples.length - width) / STEP)));
  for (let k = 0; k < out.length; k++) out[k] = Math.hypot(re[k * STEP + width] - re[k * STEP], im[k * STEP + width] - im[k * STEP]) / width;
  return out;
}

function onsetsOf(samples, rate, hz) {
  const envelope = envelopeOf(samples, rate, hz);
  const floor = quantile(envelope, 0.5);
  const peak = quantile(envelope, 0.998);
  if (!(peak > floor * LEAST_OVER_FLOOR)) return [];
  const threshold = floor + RISE * (peak - floor);
  const onsets = [];
  let quietSince = 0;
  for (let k = 1; k < envelope.length; k++) {
    if (envelope[k] < threshold) continue;
    const at = (k * STEP + rate * ENVELOPE_MS / 1000 * RISE) / rate * 1000;
    if (at - quietSince > REST_MS) onsets.push(at);
    quietSince = at;
  }
  return onsets;
}

function onsetsInTake(dir, hz) {
  const meta = JSON.parse(fs.readFileSync(path.join(dir, 'meta.json'), 'utf8'));
  const bytes = fs.readFileSync(path.join(dir, 'cap.wav'));
  const samples = new Float64Array(Math.floor((bytes.length - WAV_HEADER_BYTES) / FRAME_BYTES));
  for (let i = 0; i < samples.length; i++) samples[i] = bytes.readInt32LE(WAV_HEADER_BYTES + i * FRAME_BYTES) / 2 ** 31;
  const origins = meta.captureClock.map((c) => c.origin);
  if (!origins.length) return { onsets: [], lostAudio: true };
  const origin = quantile(origins, 0.5);
  return { onsets: onsetsOf(samples, bytes.readUInt32LE(24), hz).map((ms) => origin + ms), lostAudio: Math.max(...origins) - Math.min(...origins) > 3 || meta.overruns > 0 };
}

const INPUT_CEILING_DBFS = -3;

const HEARD_BEFORE_THE_CLEAR_MS = 3000, HEARD_AFTER_THE_CLEAR_MS = 1000;

function listenedTo(dir, origin, rate, length) {
  const file = path.join(dir, 'plan.json');
  const plan = fs.existsSync(file) ? JSON.parse(fs.readFileSync(file, 'utf8')) : {};
  const windows = (plan.stages || []).filter((s) => s.from && s.passes).map((s) => [s.from, s.from + s.passes * plan.periodMs]);
  if (!windows.length || origin === null) return [[0, length]];
  if (plan.clearedAt) windows.push([plan.clearedAt - HEARD_BEFORE_THE_CLEAR_MS, plan.clearedAt + HEARD_AFTER_THE_CLEAR_MS]);
  const place = (ms) => Math.max(0, Math.min(length, Math.round((ms - origin) * rate / 1000)));
  return windows.map(([from, to]) => [place(from), place(to)]);
}

function samplesInTake(dir) {
  const meta = JSON.parse(fs.readFileSync(path.join(dir, 'meta.json'), 'utf8'));
  const bytes = fs.readFileSync(path.join(dir, 'cap.wav'));
  const rate = bytes.readUInt32LE(24);
  const samples = new Float64Array(Math.floor((bytes.length - WAV_HEADER_BYTES) / FRAME_BYTES));
  for (let i = 0; i < samples.length; i++) samples[i] = bytes.readInt32LE(WAV_HEADER_BYTES + i * FRAME_BYTES) / 2 ** 31;
  const origins = meta.captureClock.map((c) => c.origin);
  const sameSamplesAsTheMc420 = /aloop_looper/.test(meta.source || '');
  const apart = sameSamplesAsTheMc420 ? Math.max(0, ...origins.slice(1).map((o, k) => Math.abs(o - origins[k]))) : Math.max(...origins) - Math.min(...origins);
  const origin = origins.length ? quantile(origins, 0.5) : null;
  let peak = 0;
  for (const [from, to] of listenedTo(dir, origin, rate, samples.length)) for (let i = from; i < to; i++) peak = Math.max(peak, Math.abs(samples[i]));
  const peakDbfs = 20 * Math.log10(Math.max(peak, 1e-9));
  const atTheCeiling = !sameSamplesAsTheMc420 && peakDbfs >= INPUT_CEILING_DBFS
    ? 'the recording input reaches its ceiling, peak ' + peakDbfs.toFixed(1) + ' dBFS: turn its gain down' : null;
  return { samples, rate, origin, lostAudio: !origins.length || apart > 3 || meta.overruns > 0, atTheCeiling };
}

function sharpestBend(samples, from, to) {
  let most = 0;
  for (let i = Math.max(2, from); i < Math.min(samples.length, to); i++) most = Math.max(most, Math.abs(samples[i] - 2 * samples[i - 1] + samples[i - 2]));
  return most;
}

const CUT_WINDOW_SAMPLES = 48;
const CUT_DROP_DB = -25;
const CUT_HELD_WINDOWS = 3;
const CUT_RECENT_WINDOWS = 20;
const CUT_STARTS_AT_THE_SOUNDS_LEVEL = 0.5;

function cutAt(dir, atMs, beforeMs, afterMs) {
  const { samples, rate, origin } = samplesInTake(dir);
  if (origin === null) return null;
  const place = (ms) => Math.round((ms - origin) * rate / 1000);
  const from = place(atMs - beforeMs), to = place(atMs + afterMs);
  if (from < 0 || to > samples.length) return null;
  const levels = [];
  for (let i = from; i + CUT_WINDOW_SAMPLES <= to; i += CUT_WINDOW_SAMPLES) {
    let sum = 0;
    for (let j = i; j < i + CUT_WINDOW_SAMPLES; j++) sum += samples[j] * samples[j];
    levels.push(Math.sqrt(sum / CUT_WINDOW_SAMPLES));
  }
  let deepest = 0;
  for (let k = 1; k + CUT_HELD_WINDOWS < levels.length; k++) {
    if (levels[k - 1] < 1e-4 || levels[k - 1] < CUT_STARTS_AT_THE_SOUNDS_LEVEL * Math.max(...levels.slice(Math.max(0, k - CUT_RECENT_WINDOWS), k))) continue;
    const held = Math.max(...levels.slice(k + 1, k + 1 + CUT_HELD_WINDOWS));
    deepest = Math.min(deepest, 20 * Math.log10(Math.max(held, 1e-9) / levels[k - 1]));
  }
  return { dropDb: deepest, sustainedDb: 20 * Math.log10(Math.max(levels[0] || 0, 1e-9)) };
}

function clickAt(dir, atMs, beforeMs, afterMs) {
  const { samples, rate, origin } = samplesInTake(dir);
  if (origin === null) return null;
  const place = (ms) => Math.round((ms - origin) * rate / 1000);
  const before = sharpestBend(samples, place(atMs - beforeMs), place(atMs - 100));
  const after = sharpestBend(samples, place(atMs - 100), place(atMs + afterMs));
  if (!before) return null;
  return { before, after, louderDb: 20 * Math.log10(Math.max(after, 1e-9) / before) };
}

module.exports = { cutAt, CUT_DROP_DB, sharpestBend, clickAt, noteHz, onsetsOf, onsetsInTake, samplesInTake, quantile };
