'use strict';

const fs = require('fs');
const path = require('path');

const kRepo = path.resolve(__dirname, '..');
const kChecks = 'test/CMakeLists.txt';
const kHostTests = '.github/workflows/host-tests.yml';
const kWorkflows = '.github/workflows';
const kHostCheckRunners = new Set(['host-tests.yml', 'pipeline.yml']);
const kRunnerOnlyChecks = new Map([
  ['device-shapes.yml', 'shapes the runner kernel and its devices'],
  ['display-beat.yml', 'measures real time as root on ptys and boots a guest with vkms'],
  ['test-image-services.yml', 'needs root, nftables, docker containers or the Alpine release download'],
  ['test-audio-setups.yml', 'checks the Pi rows against a sparse checkout of the pinned Raspberry Pi kernel'],
  ['build-audio-injector.yml', 'builds the rig audio injector from test/hardware, runs no check'],
  ['build-link-probe.yml', 'builds the rig Link peer from test/hardware, runs no check'],
  ['wifi-clock.yml', 'turns address randomisation off on the runner and plays its own jams on an x86-64 aloop'],
  ['pages.yml', 'builds the controller site generator, runs no check'],
]);

const kOncePerLane = [
  'node tools/loop-quantization-sim/first-take-phrase-offset.js',
  'node tools/loop-quantization-sim/join-race-tempo-authority.js',
  'node tools/ci-contract-check.js',
  'node tools/loop-quantization-sim/visual-beat-cue.js',
  'node tools/loop-quantization-sim/first-take-beat-index.js',
  'node tools/loop-quantization-sim/phrase-rebase-backwards.js',
  'sh test/clock-follower/run.sh',
];

const kNegativeControls = [
  'exponent-quantize.js --all-beats',
  'punch-after-stop.js --legacy',
  'varispeed-release-link.js --legacy',
  'first-take-phrase-offset.js --legacy-peer-gate',
  'visual-beat-cue.js --control',
  'visual-beat-cue.js --no-index-fix',
  'first-take-beat-index.js --no-fix',
  'led-flash-schedule.js --no-fix',
  'phrase-rebase-backwards.js --no-fix',
  'phrase-rebase-backwards.js --stale-hold',
  '--wrong-expectation',
  '--no-gap',
];

const kPhraseAnchorChecks = [
  'aloop_check("Take speed survives tempo drift"',
  'aloop_check("Grid snap never drops recorded content"',
  'aloop_check("Content phase anchor"',
  'aloop_check("Master length jitter"',
];

function read(file) {
  return fs.readFileSync(path.join(kRepo, file), 'utf8').replace(/\r/g, '');
}

function linesOf(text) {
  return text.split('\n').map((line) => line.trim());
}

function countLines(lines, line) {
  return lines.filter((l) => l === line).length;
}

function requireExactlyOnce(lines, line) {
  const count = countLines(lines, line);
  return { what: line, detail: count + ' step line(s)', ok: count === 1 };
}

function hostCheckWorkflows() {
  return fs.readdirSync(path.join(kRepo, kWorkflows)).filter((name) => /\.ya?ml$/.test(name)).filter((name) => {
    if (kHostCheckRunners.has(name) || kRunnerOnlyChecks.has(name)) return false;
    const text = read(path.join(kWorkflows, name));
    const triggered = /^on:[\s\S]*?^\s*(push|pull_request):/m.test(text.split(/^jobs:/m)[0]);
    const runsChecks = /(^|[\s"'=])(test|tools\/loop-quantization-sim)\/[\w.-]+/m.test(text.split(/^jobs:/m)[1] ?? '') || /\bctest\b/.test(text);
    return triggered && runsChecks;
  });
}

function main() {
  const checksText = read(kChecks);
  const checkLines = linesOf(checksText);
  const hostTests = read(kHostTests);
  const results = [];
  for (const line of kOncePerLane) results.push(requireExactlyOnce(checkLines, line));
  for (const control of kNegativeControls) {
    results.push({ what: 'negative control ' + control, detail: '', ok: checksText.includes(control) });
  }
  for (const check of kPhraseAnchorChecks) {
    results.push({ what: check + ' in the device lane', detail: '', ok: checksText.split('if(ALOOP_TEST_LANE STREQUAL "device")')[1]?.split('endif()\n\nif(')[0]?.includes(check) ?? false });
  }
  results.push({ what: 'the phrase-anchor harness builds with the aloop flags', detail: '', ok: /aloop_device_cxx\(phrase_anchor "test\/phrase-anchor\/phrase_anchor\.cpp src\/dsp\/loop_engine\.cpp/.test(checksText) });
  results.push({ what: 'the DawDreamer reference runs on dsp/loop.dsp', detail: '', ok: checksText.includes('python3 test/phrase-anchor/verify_phase_anchor.py') && /dawdreamer-reference-\$\{\{ hashFiles\('dsp\/loop\.dsp'/.test(hostTests) });
  results.push({ what: 'host-tests is callable by the pipeline and by hand', detail: '', ok: /^\s+workflow_call:/m.test(hostTests) && /^\s+workflow_dispatch:/m.test(hostTests) });
  results.push({ what: 'host-tests runs on every push, with no path filter', detail: '', ok: !/^\s+paths:/m.test(hostTests) });
  for (const lane of ['device', 'slow']) {
    results.push({ what: 'host-tests runs the ' + lane + ' lane', detail: '', ok: hostTests.includes("sh test/host-tests/run.sh " + lane + "'") });
  }
  const shares = /^\s+share: \[([\d, ]+)\]$/m.exec(hostTests)?.[1].split(',').map(Number) ?? [];
  const everyShare = shares.length > 0 && shares.every((share, at) => share === at + 1);
  results.push({ what: 'host-tests runs the glibc lane, its shares together every check', detail: '', ok: everyShare && hostTests.includes("sh test/host-tests/run.sh glibc -I ${{ matrix.share }},," + shares.length + "'") });
  const strays = hostCheckWorkflows();
  results.push({ what: 'no push-triggered workflow outside host-tests runs host checks', detail: strays.join(', '), ok: strays.length === 0 });
  const failed = results.filter((r) => !r.ok);
  for (const r of results) console.log('  ' + r.what + (r.detail ? ' (' + r.detail + ')' : '') + ': ' + (r.ok ? 'ok' : 'FAIL'));
  console.log(failed.length === 0 ? 'CI workflow contract: PASS' : 'CI workflow contract: FAIL (' + failed.length + ')');
  process.exit(failed.length === 0 ? 0 : 1);
}

if (require.main === module) main();
module.exports = { countLines, requireExactlyOnce, hostCheckWorkflows };
