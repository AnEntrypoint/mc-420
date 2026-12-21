#!/usr/bin/env node
const { execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const repo = path.resolve(process.argv[2] || path.join(__dirname, '..'));
const git = (...args) => execFileSync('git', ['-C', repo, ...args], { encoding: 'utf8', maxBuffer: 64 << 20 });
const modes = new Map(git('ls-files', '-s').trim().split('\n').map((line) => {
  const [meta, file] = line.split('\t');
  return [file, meta.split(' ')[0]];
}));
const docs = [...modes.keys()].filter((f) => f.endsWith('.md'));
const WRAPPERS = new Set(['sudo', 'setsid', 'nohup', 'exec', 'env', 'time', 'nice', 'ionice', 'chrt', 'taskset', 'systemd-run', 'timeout']);
const VALUE_FLAGS = new Set(['-u', '-g', '-n', '-s', '-k', '-p', '--unit', '--property', '--signal', '--kill-after', '-c']);
const FENCE = /^\s*```/;
const INLINE = /`([^`]+)`/g;

function hasShebang(file) {
  try {
    const fd = fs.openSync(path.join(repo, file), 'r');
    const head = Buffer.alloc(2);
    fs.readSync(fd, head, 0, 2, 0);
    fs.closeSync(fd);
    return head.toString() === '#!';
  } catch (e) {
    return false;
  }
}

function isScript(file) {
  return file.endsWith('.sh') || hasShebang(file);
}

function commandWords(line) {
  const words = [];
  for (const segment of line.split(/&&|\|\||;|\|/)) {
    const tokens = segment.trim().replace(/^\$\s+/, '').split(/\s+/).filter(Boolean);
    let i = 0;
    while (i < tokens.length) {
      const t = tokens[i];
      if (/^[A-Za-z_][A-Za-z0-9_]*=/.test(t)) { i++; continue; }
      if (WRAPPERS.has(t)) {
        i++;
        while (i < tokens.length && (tokens[i].startsWith('-') || /^[0-9.]+[smhd]?$/.test(tokens[i]) || /^[A-Za-z_][A-Za-z0-9_]*=/.test(tokens[i]))) {
          if (VALUE_FLAGS.has(tokens[i])) i++;
          i++;
        }
        continue;
      }
      words.push(t);
      break;
    }
  }
  return words;
}

function repoFile(word) {
  const clean = word.replace(/^['"(]+|['")]+$/g, '');
  const rel = clean.startsWith(repo + '/') ? clean.slice(repo.length + 1) : clean.replace(/^\.\//, '');
  return modes.has(rel) ? rel : null;
}

const offenders = new Map();
let calls = 0;
for (const doc of docs) {
  const text = fs.readFileSync(path.join(repo, doc), 'utf8');
  const lines = [];
  let inBlock = false;
  for (const raw of text.split('\n')) {
    if (FENCE.test(raw)) { inBlock = !inBlock; continue; }
    if (inBlock) lines.push(raw.replace(/\s+#\s.*$/, ''));
    else for (const m of raw.matchAll(INLINE)) if (/\s/.test(m[1].trim())) lines.push(m[1]);
  }
  for (const line of lines) {
    for (const word of commandWords(line)) {
      const file = repoFile(word);
      if (!file || !isScript(file)) continue;
      calls++;
      const faults = [];
      if (modes.get(file) !== '100755') faults.push('mode ' + modes.get(file) + ' in git');
      if (!hasShebang(file)) faults.push('no #! line');
      if (faults.length) {
        if (!offenders.has(file)) offenders.set(file, { faults, docs: new Set() });
        offenders.get(file).docs.add(doc);
      }
    }
  }
}
for (const [file, o] of offenders) {
  console.log('not directly executable (' + o.faults.join(', ') + '): ' + file + ' -- run directly in ' + [...o.docs].join(', '));
}
console.log(JSON.stringify({ pass: offenders.size === 0, directCalls: calls, offenders: offenders.size }));
process.exit(offenders.size === 0 ? 0 : 1);
