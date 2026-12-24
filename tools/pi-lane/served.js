'use strict';
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const SHA = /[0-9a-f]{40}/i;

function readText(file) {
  try { return fs.readFileSync(file, 'utf8').trim(); } catch (e) { return null; }
}

const SERVED_RECORD = 'aloop.served';
const payloads = new Map();

const commitIn = (value) => ((String(value || '').match(SHA) || [])[0] || '').toLowerCase() || null;

function sha256(bytes) {
  return crypto.createHash('sha256').update(bytes).digest('hex');
}

function parseJson(bytes) {
  try { return bytes ? JSON.parse(bytes.toString('utf8')) : null; } catch (e) { return null; }
}

function servedPayload(servedRoot) {
  const archive = path.join(servedRoot, 'aloop.apkovl.tar.gz');
  let stat;
  try { stat = fs.statSync(archive); } catch (e) { return null; }
  const key = stat.size + ':' + stat.mtimeMs;
  const known = payloads.get(archive);
  if (known && known.key === key) return known.value;
  let value = { binarySha256: null, buildRecord: null };
  try {
    const tar = zlib.gunzipSync(fs.readFileSync(archive));
    const entry = (wanted) => tarEntry(tar, (name) => name.replace(/^\.?\//, '') === wanted);
    const binary = entry('opt/aloop/aloop');
    value = { binarySha256: binary ? sha256(binary) : null, buildRecord: parseJson(entry('opt/aloop/aloop.build')) };
  } catch (e) {}
  payloads.set(archive, { key, value });
  return value;
}

function fromShaFile(servedShaFile) {
  const built = readText(servedShaFile + '.built');
  const plain = readText(servedShaFile);
  const record = built !== null ? built : plain !== null && plain.includes(':') ? plain : null;
  if (!record) return null;
  const [bin, lv2] = record.split(':');
  const sha = commitIn(bin);
  return sha ? { sha, lv2Sha: commitIn(lv2) || sha, pinned: built !== null, followsGreen: true, source: built !== null ? servedShaFile + '.built' : servedShaFile } : null;
}

function fromServedRecord(servedRoot) {
  for (const file of [path.join(servedRoot, SERVED_RECORD), path.join(path.dirname(servedRoot), SERVED_RECORD)]) {
    const text = readText(file);
    if (!text) continue;
    const record = parseJson(Buffer.from(text));
    const sha = commitIn(record ? record.commit : text);
    if (sha) return { sha, lv2Sha: sha, pinned: true, followsGreen: false, source: file };
  }
  return null;
}

function servedBuild({ servedShaFile, servedRoot, servedSha = null }) {
  const payload = servedPayload(servedRoot);
  const binarySha256 = payload ? payload.binarySha256 : null;
  const recorded = fromShaFile(servedShaFile) || fromServedRecord(servedRoot);
  if (recorded) return { ...recorded, binarySha256 };
  if (!binarySha256) return null;
  const built = commitIn(payload.buildRecord && payload.buildRecord.commit);
  if (built) return { sha: built, lv2Sha: built, pinned: true, followsGreen: false, source: 'opt/aloop/aloop.build in the served apkovl', binarySha256 };
  const given = commitIn(servedSha);
  if (given) return { sha: given, lv2Sha: given, pinned: true, followsGreen: false, source: '--sha', binarySha256 };
  return { sha: null, binarySha256, source: null };
}

function cString(buffer, from, length) {
  const slice = buffer.subarray(from, from + length);
  const end = slice.indexOf(0);
  return slice.subarray(0, end < 0 ? length : end).toString('utf8');
}

function tarEntry(tar, wanted) {
  let longName = null;
  for (let at = 0; at + 512 <= tar.length;) {
    const header = tar.subarray(at, at + 512);
    if (header.every((b) => b === 0)) return null;
    const size = parseInt(cString(header, 124, 12).trim() || '0', 8);
    const type = String.fromCharCode(header[156] || 48);
    const data = tar.subarray(at + 512, at + 512 + size);
    at += 512 + Math.ceil(size / 512) * 512;
    if (type === 'L') { longName = cString(data, 0, size); continue; }
    if (type === 'x') {
      const pathRecord = data.toString('utf8').match(/\d+ path=([^\n]*)\n/);
      if (pathRecord) longName = pathRecord[1];
      continue;
    }
    const prefix = cString(header, 345, 155);
    const name = longName || (prefix ? prefix + '/' : '') + cString(header, 0, 100);
    longName = null;
    if ((type === '0' || type === '\0') && wanted(name)) return data;
  }
  return null;
}

function servedBinarySha256(servedRoot) {
  const payload = servedPayload(servedRoot);
  return payload ? payload.binarySha256 : null;
}

function tarOf(entries) {
  const blocks = [];
  for (const [name, content] of entries) {
    const header = Buffer.alloc(512);
    header.write(name, 0, 100);
    header.write('0000755\0', 100);
    header.write('0000000\0', 108);
    header.write('0000000\0', 116);
    header.write(content.length.toString(8).padStart(11, '0') + '\0', 124);
    header.write('00000000000\0', 136);
    header.write('        ', 148);
    header[156] = 48;
    header.write('ustar\0' + '00', 257);
    let sum = 0;
    for (const b of header) sum += b;
    header.write(sum.toString(8).padStart(6, '0') + '\0 ', 148);
    blocks.push(header, content, Buffer.alloc((512 - (content.length % 512)) % 512));
  }
  blocks.push(Buffer.alloc(1024));
  return zlib.gzipSync(Buffer.concat(blocks));
}

const identity = (build) => (build ? (build.sha || 'no-commit') + '@' + (build.binarySha256 || 'no-binary').slice(0, 16) : null);

module.exports = { SERVED_RECORD, servedBuild, servedBinarySha256, identity, tarEntry, tarOf };
