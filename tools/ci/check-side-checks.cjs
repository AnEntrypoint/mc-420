'use strict';
const { judge, sideCheckWorkflows } = require('./side-checks.cjs');
const run = (head_sha, conclusion, status = 'completed') => ({ head_sha, conclusion, status });
const upTo = (...shas) => (sha) => shas.includes(sha);
const state = (runs, ancestors) => judge(runs, ancestors).state;
const results = {
  newestAncestorGreen: state([run('later', 'failure'), run('mine', 'success'), run('old', 'failure')], upTo('mine', 'old')) === 'green',
  olderRedStillCounts: state([run('old', 'failure')], upTo('mine', 'old')) === 'red',
  runningIsWaitedFor: state([run('mine', null, 'in_progress'), run('old', 'success')], upTo('mine', 'old')) === 'running',
  cancelledTakesTheRunThatReplacedIt: state([run('later', 'success'), run('mine', 'cancelled'), run('old', 'success')], upTo('mine', 'old')) === 'green',
  cancelledWithoutSuccessorIsRed: state([run('mine', 'cancelled'), run('old', 'success')], upTo('mine', 'old')) === 'red',
  neverRun: state([run('later', 'failure')], upTo('mine')) === 'none',
  findsTheWorkflows: ['device-shapes.yml', 'wifi-clock.yml'].every((f) => sideCheckWorkflows().includes(f)),
};
const pass = Object.values(results).every(Boolean);
console.log(JSON.stringify({ pass, ...results, workflows: sideCheckWorkflows() }));
if (!pass) process.exitCode = 1;
