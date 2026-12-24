'use strict';
const fs = require('fs');
const path = require('path');
const { PLAYED, PROVES, allowedWith, linesOf, playTheNight, functionIds } = require('../../tools/pi-window/night.cjs');
const { STEPS } = require('../../tools/pi-window/bench-steps.cjs');

const REPO = path.resolve(__dirname, '..', '..');
let failures = 0;
const expect = (what, good, said) => { console.log((good ? 'ok   ' : 'FAIL ') + what + (good ? '' : ': ' + JSON.stringify(said))); if (!good) failures++; };

(async () => {
  const { labOf } = await import('../../docs/proofs/lab.mjs');
  const ids = functionIds(fs.readFileSync(path.join(REPO, 'tools/proofs/functions.tsv'), 'utf8'));
  const known = STEPS.map((s) => s.id);
  expect('every step of the bench is played at night, and nothing else is named', known.every((id) => PLAYED.includes(id)) && PLAYED.every((id) => known.includes(id)), [known.filter((id) => !PLAYED.includes(id)), PLAYED.filter((id) => !known.includes(id))]);
  expect('a proof names only functions and steps there are', Object.entries(PROVES).every(([id, steps]) => ids.includes(id) && steps.every((s) => known.includes(s))), PROVES);

  expect('without a netboot server no step that restarts the board is played', !allowedWith('aloop', 'boot') && !allowedWith('aloop', 'power-cut') && allowedWith('aloop', 'crash') && allowedWith('board', 'boot'), PLAYED.filter((id) => allowedWith('aloop', id)));

  const night = async (answers, loads = []) => {
    const played = [], waits = [];
    const said = await playTheNight({
      steps: Object.keys(answers), say: () => {}, wait: async (ms) => waits.push(ms), load: () => loads.shift() ?? 0,
      play: async (step, attempt) => { played.push(step + attempt); return answers[step][Math.min(attempt, answers[step].length) - 1]; },
    });
    return { ...said, played, waits };
  };
  const step = (state, why = null, code = 0) => ({ code, result: { state, why, what: 'what it does', rows: [], at: '2026-12-24T02:00:00.000Z' } });
  const lost = step('NOT_MEASURED', 'the recorder lost audio');

  const retaken = await night({ 'loop-undo': [lost, step('PASS')] }, [0.9, 0.9, 0.1]);
  expect('a take that lost audio is taken again once the computer is quiet', retaken.played.join() === 'loop-undo1,loop-undo2' && retaken.waits.length === 2 && retaken.results.get('loop-undo').state === 'PASS', retaken);
  const given = await night({ 'loop-undo': [lost] });
  expect('three lost takes are not known, not passed', given.played.length === 3 && given.results.get('loop-undo').state === 'NOT_MEASURED', given.played);
  const failed = await night({ crash: [step('FAIL')], replug: [step('NOT_MEASURED', 'no clock output: the KO is not plugged in')] });
  expect('a failure and a part that is missing are not taken again', failed.played.join() === 'crash1,replug1', failed.played);
  const hands = await night({ crash: [step('PASS', null, 3)], replug: [step('PASS')] });
  expect('somebody who plays ends the night', hands.played.join() === 'crash1' && hands.stopped === 'somebody plays', hands);

  const results = new Map([['loop-undo', retaken.results.get('loop-undo')], ['crash', failed.results.get('crash')], ['ko-start', step('PASS').result]]);
  const lines = linesOf({ ids, results, build: 'a'.repeat(40), run: 'night-2026-12-24' });
  const read = labOf([lines.map((l) => JSON.stringify(l)).join('\n')], ids);
  expect('the page takes every line', read.refusedCount === 0 && lines.length === ids.length, read.refused);
  const state = (id) => read.functions[id].state;
  expect('passed checks without a planted fault are played right, never proven', state('loop/undo') === 'right' && state('loop/top') === 'right', [state('loop/undo'), state('loop/top')]);
  expect('a failed check is wrong', state('keep/crash') === 'wrong');
  expect('half of the checks played is not known', state('tempo/clock') === 'unknown');
  expect('a function the bench does not play is not known', state('keep/usb') === 'unknown');
  console.log(failures ? 'FAIL' : 'PASS');
  process.exit(failures ? 1 : 0);
})();
