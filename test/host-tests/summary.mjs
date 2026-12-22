#!/usr/bin/env node
import { existsSync, readFileSync } from 'node:fs';

const [junitPath, lane = '', buildLogPath = ''] = process.argv.slice(2);
if (!junitPath) {
  console.error('usage: summary.mjs <junit.xml> [lane] [build.log]');
  process.exit(2);
}

const decode = (s) => s.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&#(\d+);/g, (_, n) => String.fromCharCode(Number(n))).replace(/&amp;/g, '&');
const attribute = (tag, name) => {
  const m = tag.match(new RegExp(name + '="([^"]*)"'));
  return m ? decode(m[1]) : '';
};
const lastLines = (text, n) => text.trimEnd().split('\n').slice(-n).join('\n');
const cell = (s) => s.replace(/\|/g, '\\|').replace(/\n/g, ' ');

if (!existsSync(junitPath)) {
  console.log(`### Host tests${lane ? ', ' + lane + ' lane' : ''}: no results\n\nctest wrote no ${junitPath}; the configure or build step above failed before any check ran.`);
  process.exit(0);
}
const xml = readFileSync(junitPath, 'utf8');
const cases = [...xml.matchAll(/<testcase\b([^>]*)>([\s\S]*?)<\/testcase>/g)].map(([, head, body]) => {
  const skipped = body.match(/<skipped message="([^"]*)"/);
  const labels = body.match(/name="cmake_labels" value="([^"]*)"/);
  const out = body.match(/<system-out>([\s\S]*?)<\/system-out>/);
  return {
    name: attribute(head, 'name'),
    status: attribute(head, 'status'),
    seconds: Number(attribute(head, 'time')) || 0,
    skipped: skipped ? decode(skipped[1]) : '',
    labels: labels ? decode(labels[1]).split(';').filter(Boolean) : [],
    output: out ? decode(out[1]) : '',
  };
});

const failed = cases.filter((c) => c.status === 'fail');
const blocked = cases.filter((c) => c.status === 'notrun' && /depend/i.test(c.skipped + c.output));
const skipped = cases.filter((c) => c.status === 'notrun' && !blocked.includes(c));
const passed = cases.filter((c) => c.status === 'run');
const area = (c) => c.labels.filter((l) => !['glibc', 'device', 'slow', 'fast'].includes(l)).join(', ');
const wall = Number(attribute(xml.match(/<testsuite\b[^>]*>/)?.[0] ?? '', 'time')) || 0;

const lines = [];
lines.push(`### Host tests${lane ? ', ' + lane + ' lane' : ''}: ${passed.length} passed, ${failed.length} failed, ${blocked.length} blocked, ${skipped.length} skipped of ${cases.length} (${wall} s)`);
if (buildLogPath && existsSync(buildLogPath)) {
  const broken = [...readFileSync(buildLogPath, 'utf8').matchAll(/^FAILED: (?:\[code=\d+\] )?(\S+)/gm)].map((m) => m[1]);
  if (broken.length) lines.push('', `**${broken.length} build steps failed**, so the checks that run them fail below: ${broken.map((b) => '`' + b + '`').join(', ')}`);
}
if (failed.length) {
  lines.push('', '| failed check | area | seconds | last output line |', '| --- | --- | --- | --- |');
  for (const c of failed) lines.push(`| ${cell(c.name)} | ${area(c)} | ${c.seconds.toFixed(1)} | ${cell(lastLines(c.output, 1)).slice(0, 200)} |`);
  for (const c of failed) lines.push('', `<details><summary>${c.name}</summary>\n\n\`\`\`\n${lastLines(c.output, 40).slice(-6000)}\n\`\`\`\n</details>`);
}
if (blocked.length) {
  lines.push('', '| blocked check | because |', '| --- | --- |');
  for (const c of blocked) lines.push(`| ${cell(c.name)} | ${cell(lastLines(c.output || c.skipped, 1))} |`);
}
if (skipped.length) {
  lines.push('', '| skipped check | why |', '| --- | --- |');
  for (const c of skipped) lines.push(`| ${cell(c.name)} | ${cell(lastLines(c.output, 1) || c.skipped)} |`);
}
const counted = cases.filter((c) => c.labels.includes('counts') && c.status === 'run');
for (const c of counted) lines.push('', `<details><summary>${c.name}</summary>\n\n\`\`\`\n${lastLines(c.output, 60).slice(-8000)}\n\`\`\`\n</details>`);
const slowest = [...cases].sort((a, b) => b.seconds - a.seconds).slice(0, 8);
lines.push('', 'slowest: ' + slowest.map((c) => `${c.name.slice(0, 60)} ${c.seconds.toFixed(0)} s`).join('; '));
console.log(lines.join('\n'));
