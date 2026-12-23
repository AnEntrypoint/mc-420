import { hmacHex, kept } from './wire.js';

const PRIME = (1n << 255n) - 19n;
const within = (x) => ((x % PRIME) + PRIME) % PRIME;
const fromHex = (hex) => Uint8Array.from(hex.match(/../g) ?? [], (two) => parseInt(two, 16));
const toHex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
const numberOf = (bytes) => BigInt('0x' + toHex(Uint8Array.from(bytes).reverse()));

function inverse(x) {
  let out = 1n;
  for (let bit = 254n; bit >= 0n; bit--) {
    out = out * out % PRIME;
    if ((PRIME - 2n) >> bit & 1n) out = out * x % PRIME;
  }
  return out;
}

export function curve25519(secret, point) {
  const k = Uint8Array.from(secret);
  k[0] &= 248;
  k[31] = k[31] & 127 | 64;
  const scalar = numberOf(k), x1 = within(numberOf(point) & (1n << 255n) - 1n);
  let x2 = 1n, z2 = 0n, x3 = x1, z3 = 1n;
  for (let t = 254n; t >= 0n; t--) {
    const swap = scalar >> t & 1n;
    if (swap) [x2, z2, x3, z3] = [x3, z3, x2, z2];
    const a = x2 + z2, b = x2 - z2, aa = a * a % PRIME, bb = b * b % PRIME, e = aa - bb, da = (x3 - z3) * a % PRIME, cb = (x3 + z3) * b % PRIME;
    x3 = within((da + cb) ** 2n);
    z3 = within(x1 * within((da - cb) ** 2n));
    x2 = within(aa * bb);
    z2 = within(e * (aa + 121665n * e));
    if (swap) [x2, z2, x3, z3] = [x3, z3, x2, z2];
  }
  return fromHex(within(x2 * inverse(z2)).toString(16).padStart(64, '0')).reverse();
}

export function sealedFor(theirs, text, token = kept.get('key')?.token ?? '', secret = crypto.getRandomValues(new Uint8Array(32))) {
  const mine = toHex(curve25519(secret, Uint8Array.of(9, ...new Uint8Array(31)))), shared = curve25519(secret, fromHex(theirs));
  if (!shared.some((b) => b)) throw new Error('The MC-420 sent a key that protects nothing');
  const key = hmacHex(token, toHex(shared) + mine + theirs), body = new TextEncoder().encode(text);
  for (let at = 0; at < body.length; at += 32) fromHex(hmacHex(key, 'stream' + at / 32)).forEach((b, i) => { if (at + i < body.length) body[at + i] ^= b; });
  const hidden = toHex(body);
  return { key: mine, box: hmacHex(key, 'tag' + hidden) + hidden };
}
