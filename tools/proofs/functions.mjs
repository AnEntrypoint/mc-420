import { existsSync, readFileSync } from 'node:fs';
import { CONTROLS, DIAL_PAGES, SHIFT_JOBS } from '../../web/src/catalog.js';

const beside = (name) => readFileSync(new URL(name, import.meta.url), 'utf8');
const linesOf = (text) => text.split('\n').filter(Boolean).map((line) => line.split('\t'));
const { holds } = JSON.parse(beside('../../web/panels.json'));

export const functions = [
  ...holds.flatMap((h) => h.dials.flatMap((d, i) => (d.picture ? [{ id: 'hold/' + h.name + '/' + (i + 1), group: h.name + ' held', name: 'dial ' + (i + 1) + ' ' + d.name }] : []))),
  ...CONTROLS.filter((c) => !['Loops', 'Dials'].includes(c.group)).map((c) => ({ id: 'press/' + c.id, group: c.group, name: c.label })),
  ...SHIFT_JOBS.map((job) => ({ id: 'shift/' + job.note, group: 'SHIFT', name: job.word })),
  ...DIAL_PAGES.flatMap((page, at) => page.dials.flatMap((name, i) => (name ? [{ id: 'dial/' + at + '/' + (i + 1), group: page.name + ' dials', name }] : []))),
  ...linesOf(beside('functions.tsv')).map(([id, group, name]) => ({ id, group, name })),
];
export const coverage = linesOf(beside('checks.tsv')).map(([covers, check, fault]) => ({ covers, check, fault }));
const plantsFile = new URL('plants.json', import.meta.url);
export const plants = existsSync(plantsFile) ? JSON.parse(readFileSync(plantsFile, 'utf8')) : [];
export const covers = (pattern, id) => (pattern.endsWith('*') ? id.startsWith(pattern.slice(0, -1)) : pattern === id);
