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

module.exports = { noteHz, onsetsOf, onsetsInTake, quantile };
