'use strict';
const fs = require('fs');
const http = require('http');
const https = require('https');
const path = require('path');

const TOKEN_VARIABLES = ['PI_LANE_TOKEN', 'GITHUB_TOKEN', 'ALOOP_GITHUB_TOKEN'];

function tokenFor(cfg) {
  for (const name of TOKEN_VARIABLES) if (process.env[name]) return process.env[name].trim();
  if (!cfg.tokenFile) return null;
  if (process.platform !== 'win32' && (fs.statSync(cfg.tokenFile).mode & 0o077)) throw new Error(cfg.tokenFile + ' must be mode 600');
  return fs.readFileSync(cfg.tokenFile, 'utf8').trim();
}

function call(url, { method = 'GET', token, body, timeoutMs = 15000 } = {}) {
  return new Promise((resolve, reject) => {
    const target = new URL(url);
    const headers = { 'User-Agent': 'mc-420-pi-lane', Accept: 'application/vnd.github+json' };
    if (token) headers.Authorization = 'Bearer ' + token;
    const payload = body === undefined ? null : Buffer.from(JSON.stringify(body));
    if (payload) Object.assign(headers, { 'Content-Type': 'application/json', 'Content-Length': payload.length });
    const request = (target.protocol === 'http:' ? http : https).request(target, { method, headers, timeout: timeoutMs }, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('end', () => resolve({ status: res.statusCode, headers: res.headers, body: Buffer.concat(chunks) }));
    });
    request.on('timeout', () => request.destroy(new Error(method + ' ' + target.pathname + ' timed out after ' + timeoutMs + ' ms')));
    request.on('error', reject);
    request.end(payload || undefined);
  });
}

async function api(cfg, method, route, body) {
  const res = await call(cfg.apiBase + route, { method, body, token: tokenFor(cfg) });
  let json = null;
  try { json = JSON.parse(res.body.toString('utf8') || 'null'); } catch (e) {}
  return { status: res.status, json };
}

async function greenRun(cfg, query) {
  for (const workflow of cfg.workflows) {
    const res = await api(cfg, 'GET', '/repos/' + cfg.repo + '/actions/workflows/' + workflow + '/runs?status=success&per_page=1&' + query);
    const run = res.status === 200 && res.json && res.json.workflow_runs && res.json.workflow_runs[0];
    if (run) return { workflow, id: run.id, sha: run.head_sha.toLowerCase(), createdAt: Date.parse(run.created_at) };
  }
  return null;
}

const newestGreen = (cfg) => greenRun(cfg, 'branch=main');
const greenRunFor = (cfg, sha) => greenRun(cfg, 'head_sha=' + sha);

async function postStatus(cfg, sha, payload) {
  const res = await api(cfg, 'POST', '/repos/' + cfg.repo + '/statuses/' + sha, payload);
  return { status: res.status, ok: res.status === 201, message: res.json && res.json.message };
}

async function downloadArtifact(cfg, runId, name, dir) {
  const list = await api(cfg, 'GET', '/repos/' + cfg.repo + '/actions/runs/' + runId + '/artifacts?per_page=100');
  const artifact = list.status === 200 && list.json.artifacts.find((a) => a.name === name && !a.expired);
  if (!artifact) throw new Error('run ' + runId + ' has no unexpired artifact ' + name);
  const redirect = await call(artifact.archive_download_url, { token: tokenFor(cfg), timeoutMs: 60000 });
  const zip = redirect.status === 200 ? redirect : await call(redirect.headers.location, { timeoutMs: 120000 });
  if (zip.status !== 200) throw new Error('artifact ' + name + ' download HTTP ' + zip.status);
  fs.mkdirSync(dir, { recursive: true });
  const zipPath = path.join(dir, name + '.zip');
  fs.writeFileSync(zipPath, zip.body);
  await require('extract-zip')(zipPath, { dir: path.resolve(dir) });
  return dir;
}

module.exports = { tokenFor, call, newestGreen, greenRunFor, postStatus, downloadArtifact };
