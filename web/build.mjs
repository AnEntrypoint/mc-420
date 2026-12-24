import { createHash } from 'node:crypto';
import { brotliCompressSync, constants, gzipSync } from 'node:zlib';
import { mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Script } from 'node:vm';

const here = dirname(fileURLToPath(import.meta.url));
const out = process.argv[2];
if (!out) { console.error('usage: node web/build.mjs <out>'); process.exit(2); }

const MODULES = ['wire', 'sealed', 'clock', 'link', 'dom', 'catalog', 'surface', 'pictures', 'places', 'shelf', 'shift', 'mirror', 'blocks', 'play', 'selftest', 'status', 'setup', 'library', 'mapping', 'access', 'welcome', 'main'];
const IMPORT = /^import .*;\n/gm;
const EXPORT = /^export /gm;

const text = (name) => readFileSync(join(here, name), 'utf8');
const tagOf = (data) => createHash('sha256').update(data).digest('hex').slice(0, 12);
const script = '"use strict";(()=>{\n' + MODULES.map((m) => text('src/' + m + '.js').replace(IMPORT, '').replace(EXPORT, '').replace(/^\s+/gm, '')).join('\n') + '\n})();\n';
new Script(script);
const style = text('style.css').replace(/^\s+/gm, '').replace(/\n/g, '');
const icon = text('icon.svg');
const schema = JSON.stringify(JSON.parse(text('settings.json')));
const panels = JSON.stringify(JSON.parse(text('panels.json')));

rmSync(out, { recursive: true, force: true });
mkdirSync(out, { recursive: true });

const rows = [];
let total = 0;
function publish(path, file, type, data, keep) {
  writeFileSync(join(out, file), data);
  const packed = brotliCompressSync(data, { params: { [constants.BROTLI_PARAM_QUALITY]: 11, [constants.BROTLI_PARAM_SIZE_HINT]: data.length } });
  writeFileSync(join(out, file + '.br'), packed);
  writeFileSync(join(out, file + '.gz'), gzipSync(data, { level: 9 }));
  rows.push([path, type, file, tagOf(data), keep].join('\t'));
  total += packed.length;
  console.log(path.padEnd(28), String(data.length).padStart(7), 'raw', String(packed.length).padStart(6), 'brotli');
}
const hashed = (name, ext, type, data) => {
  const file = name + '.' + tagOf(data) + '.' + ext;
  publish('/' + file, file, type, data, 'immutable');
  return '/' + file;
};

const names = {
  SCRIPT: hashed('app', 'js', 'text/javascript; charset=utf-8', Buffer.from(script)),
  STYLE: hashed('app', 'css', 'text/css; charset=utf-8', Buffer.from(style)),
  ICON: hashed('icon', 'svg', 'image/svg+xml', Buffer.from(icon)),
};
const manifest = JSON.stringify({ name: 'MC-420', short_name: 'MC-420', start_url: '/', display: 'fullscreen', orientation: 'any', background_color: '#0b0c0a', theme_color: '#0b0c0a', icons: [{ src: names.ICON, sizes: 'any', type: 'image/svg+xml' }] });
names.MANIFEST = hashed('app', 'webmanifest', 'application/manifest+json', Buffer.from(manifest));
publish('/settings.json', 'settings.json', 'application/json', Buffer.from(schema), 'check');
publish('/panels.json', 'panels.json', 'application/json', Buffer.from(panels), 'check');
publish('/shelf.json', 'shelf.json', 'application/json', Buffer.from(JSON.stringify(JSON.parse(text('shelf.json')))), 'check');
publish('/signs.wasm', 'signs.wasm', 'application/wasm', readFileSync(join(here, 'signs/signs.wasm')), 'check');
const page = text('index.html').replace(/%([A-Z]+)%/g, (_, name) => names[name]);
publish('/', 'index.html', 'text/html; charset=utf-8', Buffer.from(page), 'check');
writeFileSync(join(out, 'assets.tsv'), rows.join('\n') + '\n');
console.log('total'.padEnd(28), ' '.repeat(11), String(total).padStart(6), 'brotli');
