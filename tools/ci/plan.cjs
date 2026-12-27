'use strict';
const { execFileSync } = require('child_process');
const crypto = require('crypto');
const fs = require('fs');
const os = require('os');
const path = require('path');

const ROOT = path.resolve(__dirname, '../..');
const KEYS_FILE = path.join(process.env.RUNNER_TEMP || os.tmpdir(), 'mc-420-pipeline-keys.json');
const TOOLCHAIN_PATHS = ['tools/ci-image', '.github/actions/ci-image'];
const ALOOP_PATHS = ['src', 'effects/home/faust', 'tools/surge', 'tools/surge-bench', 'tools/ko-sync', 'tools/host-build', 'tools/pi-lane', 'tools/pi-window/power-sampler.c', 'tools/ci/build-aloop.sh', 'tools/ci/provenance.py', 'config/aloop.conf'];
const CCACHE_FLAG_PATHS = ['src/CMakeLists.txt', 'src/faust_stages.cmake', 'tools/ci/build-aloop.sh'];
const IMAGE_PATHS = ['image', 'kernel', 'tools/ci/build-board.sh', 'tools/ci/release-body.md', '.github/workflows/pipeline.yml'];
const HOST_ALOOP_PATHS = ['src', 'effects/home/faust', 'tools/surge', 'tools/host-build'];
const PORTAL_SOUND_PATHS = ['src/portal', 'portal', 'web', 'src/dsp', 'image', 'test/portal', 'config/aloop.conf', '.github/workflows/portal-instrument.yml'];
const LV2_RECIPE_PATHS = ['tools/faust-pinned'];
const REPO_REFERENCE = /\$\{?(?:ROOT|REPO)\}?\/([A-Za-z0-9_.\/-]+)/g;

const git = (...args) => execFileSync('git', args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 256 << 20 });
const sha = (...parts) => crypto.createHash('sha256').update(parts.join('\n')).digest('hex').slice(0, 24);
const treeOf = (paths) => git('ls-tree', '-r', 'HEAD', '--', ...paths);
const keyOf = (label, paths, ...more) => sha(label, treeOf(paths), ...more);
const readEnv = (file) => Object.fromEntries(fs.readFileSync(path.join(ROOT, file), 'utf8').split('\n').filter((l) => l.includes('=')).map((l) => [l.slice(0, l.indexOf('=')), l.slice(l.indexOf('=') + 1)]));

function imageInputs() {
  const scripts = git('ls-files', 'image').split('\n').filter((f) => f.endsWith('.sh'));
  const referenced = new Set();
  for (const script of scripts) {
    for (const m of fs.readFileSync(path.join(ROOT, script), 'utf8').matchAll(REPO_REFERENCE)) {
      const clean = m[1].replace(/\/+$/, '').replace(/\.+$/, '');
      if (clean && fs.existsSync(path.join(ROOT, clean))) referenced.add(clean);
    }
  }
  return [...IMAGE_PATHS, ...referenced].sort();
}

function linkFetchKey() {
  const cmake = fs.readFileSync(path.join(ROOT, 'src/CMakeLists.txt'), 'utf8');
  return sha('fetchcontent', ...(cmake.match(/FetchContent_Declare\([^)]*\)/g) || []));
}

function keys() {
  const salt = process.env.FRESH_SALT || '';
  const toolchain = { alpine: keyOf('toolchain-alpine', TOOLCHAIN_PATHS), ubuntu: keyOf('toolchain-ubuntu', TOOLCHAIN_PATHS) };
  const bundles = JSON.parse(fs.readFileSync(path.join(ROOT, 'tools/faust-pinned/bundles.json'), 'utf8')).map((b) => ({
    ...b,
    key: keyOf('lv2-' + b.artifact, [...b.inputs, ...LV2_RECIPE_PATHS], toolchain.ubuntu, toolchain[b.flavor], salt),
  }));
  const opiPin = readEnv('kernel/opi.pin');
  const aloop = keyOf('aloop', ALOOP_PATHS, toolchain.alpine, salt);
  const shippedBundles = bundles.filter((b) => b.shipped).map((b) => b.key);
  const out = {
    toolchain_alpine: toolchain.alpine,
    aloop,
    ccache_flags: keyOf('ccache-flags', CCACHE_FLAG_PATHS),
    fetchcontent: linkFetchKey(),
    surge_source: keyOf('surge-source', ['tools/surge']),
    image: keyOf('image', imageInputs(), aloop, ...shippedBundles, salt),
    aloop_host: keyOf('aloop-host', HOST_ALOOP_PATHS, toolchain.ubuntu),
    portal_sound: keyOf('portal-sound', PORTAL_SOUND_PATHS),
    opi_base_sha256: opiPin.OPI_ARMBIAN_SHA256,
  };
  for (const b of bundles) out['lv2-' + b.artifact] = b.key;
  fs.mkdirSync(path.dirname(KEYS_FILE), { recursive: true });
  fs.writeFileSync(KEYS_FILE, JSON.stringify({ ...out, bundles }, null, 2));
  return out;
}

function cacheExists(key) {
  const repo = process.env.GITHUB_REPOSITORY;
  const refs = [...new Set([process.env.GITHUB_REF, 'refs/heads/main'].filter(Boolean))];
  return refs.some((ref) => {
    const found = JSON.parse(execFileSync('gh', ['api', '-X', 'GET', `repos/${repo}/actions/caches`, '-f', `key=${key}`, '-f', `ref=${ref}`, '-f', 'per_page=100'], { encoding: 'utf8' }));
    return found.actions_caches.some((c) => c.key === key);
  });
}

function artifactKept(run, name) {
  try {
    const found = JSON.parse(execFileSync('gh', ['api', '-X', 'GET', `repos/${process.env.GITHUB_REPOSITORY}/actions/runs/${run}/artifacts`, '-f', `name=${name}`], { encoding: 'utf8' }));
    return found.artifacts.some((a) => !a.expired);
  } catch {
    return false;
  }
}

function patchBases() {
  const [, ...rows] = fs.readFileSync('tools/netboot/patch-bases.tsv', 'utf8').trim().split('\n');
  const bases = rows.filter(Boolean).map((row) => row.split('\t')).map(([board, commit, run]) => ({ board, commit, run, short: commit.slice(0, 8) }));
  return bases.filter(({ board, commit, run, short }) => {
    const kept = cacheExists(`netboot-root-${board}-${commit}`) || artifactKept(run, `aloop-${board}-netboot-root`);
    if (!kept) process.stderr.write(`::warning::no netboot patch from ${short} on ${board}: neither the cache nor run ${run} has that root any more; drop its row from tools/netboot/patch-bases.tsv\n`);
    return kept;
  });
}

function decide() {
  const k = JSON.parse(fs.readFileSync(KEYS_FILE, 'utf8'));
  const hitVariable = (name) => 'HIT_' + name.toUpperCase().replace(/-/g, '_');
  const hit = (name) => process.env[hitVariable(name)] === 'true';
  const unrestored = k.bundles.filter((b) => b.shipped && !(hitVariable(b.artifact) in process.env));
  if (unrestored.length) throw new Error('codegen restores no cache for the shipped bundles ' + unrestored.map((b) => b.artifact).join(', ') + ': add their restore and upload steps beside the others in .github/workflows/pipeline.yml');
  const missing = (b) => (b.shipped ? !hit(b.artifact) : !cacheExists('lv2-' + b.artifact + '-' + b.key));
  const matrixOf = (list) => JSON.stringify(list.filter(missing).map(({ inputs, ...b }) => b));
  const trialOf = /^refs\/heads\/ci-test\/(.*)$/.exec(process.env.GITHUB_REF || '');
  const buildsImages = process.env.GITHUB_EVENT_NAME !== 'pull_request' && (!trialOf || trialOf[1].startsWith('image'));
  return {
    aloop: hit('aloop') ? 'cached' : 'build',
    lv2: matrixOf(k.bundles.filter((b) => b.shipped)),
    lv2dev: matrixOf(k.bundles.filter((b) => !b.shipped)),
    sounding: cacheExists('portal-sound-' + k.portal_sound) ? 'passed' : 'run',
    image: buildsImages && !cacheExists('image-' + k.image) ? 'build' : 'skip',
    'patch-bases': JSON.stringify(patchBases()),
  };
}

const commands = { keys, decide };
const command = commands[process.argv[2]];
if (!command) {
  console.error('usage: node tools/ci/plan.cjs keys|decide');
  process.exit(2);
}
for (const [name, value] of Object.entries(command())) console.log(name + '=' + value);
