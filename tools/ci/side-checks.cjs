'use strict';
const { execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const WORKFLOWS = path.resolve(__dirname, '../../.github/workflows');
const RUNS_NO_CHECK = new Set(['pipeline.yml', 'pages.yml', 'ci-image.yml']);
const POLL_SECONDS = Number(process.env.SIDE_CHECK_POLL_SECONDS || 30);

const triggersOnMain = (text) => /^ {2}push:/m.test(text.split(/^jobs:/m)[0]);

function sideCheckWorkflows(dir = WORKFLOWS) {
  return fs.readdirSync(dir).filter((f) => f.endsWith('.yml') && !RUNS_NO_CHECK.has(f) && !f.startsWith('build-') && triggersOnMain(fs.readFileSync(path.join(dir, f), 'utf8')));
}

function judge(newestFirst, isAncestor) {
  const at = newestFirst.findIndex((r) => isAncestor(r.head_sha));
  if (at < 0) return { state: 'none' };
  for (let i = at; i >= 0; i--) {
    const run = newestFirst[i];
    if (run.status !== 'completed') return { state: 'running', run };
    if (run.conclusion === 'success') return { state: 'green', run };
    if (run.conclusion !== 'cancelled' && run.conclusion !== 'skipped') return { state: 'red', run };
  }
  return { state: 'red', run: newestFirst[at] };
}

function api(query, attempts = 4) {
  for (let i = 1; ; i++) {
    try {
      return JSON.parse(execFileSync('gh', ['api', query], { encoding: 'utf8', timeout: 60000, maxBuffer: 64 << 20 }));
    } catch (e) {
      if (i === attempts) throw e;
      execFileSync('sleep', ['5']);
    }
  }
}

function main() {
  const [sha, waitMinutes] = process.argv.slice(2);
  const repo = process.env.GITHUB_REPOSITORY;
  if (!sha || !repo) {
    console.error('usage: GITHUB_REPOSITORY=<owner/repo> node tools/ci/side-checks.cjs <commit> [minutes to wait for running checks]');
    process.exit(2);
  }
  const known = new Map();
  const isAncestor = (head) => {
    if (!known.has(head)) known.set(head, ['ahead', 'identical'].includes(api('repos/' + repo + '/compare/' + head + '...' + sha).status));
    return known.get(head);
  };
  const deadline = Date.now() + Number(waitMinutes || 0) * 60000;
  for (;;) {
    const found = sideCheckWorkflows().map((workflow) => ({ workflow, ...judge(api('repos/' + repo + '/actions/workflows/' + workflow + '/runs?branch=main&event=push&per_page=50').workflow_runs, isAncestor) }));
    const running = found.filter((f) => f.state === 'running');
    const red = found.filter((f) => f.state === 'red');
    if (red.length || !running.length || Date.now() > deadline) {
      for (const f of found) console.log(f.workflow + ': ' + f.state + (f.run ? ' ' + f.run.html_url : ', it has not run up to this commit'));
      if (red.length || running.length) {
        console.log('::error::not released: ' + [...red, ...running].map((f) => f.workflow + ' is ' + f.state).join(', ') + '. Rerun or fix it; the next pipeline builds these images again');
        process.exit(1);
      }
      return;
    }
    execFileSync('sleep', [String(POLL_SECONDS)]);
  }
}

module.exports = { judge, sideCheckWorkflows };
if (require.main === module) main();
