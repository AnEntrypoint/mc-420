const BLOCK = /aloop_(check|cxx)\((?:"((?:[^"\\]|\\.)*)"|([^\s"]+))([^\n]*?\[==\[[\s\S]*?\]==\][^\n]*|[^\n]*(?:\n    "[^\n]*)*)/g;
const blocksOf = (cmake) => [...cmake.matchAll(BLOCK)].map(([text, kind, quoted, bare]) => ({ text, kind, name: (quoted ?? bare).replaceAll('\\"', '"') }));

function definitionOf(cmake, check) {
  const blocks = blocksOf(cmake), family = check.replace(/ \[[^\]]*\]$/, ' [');
  const first = blocks.find((b) => b.kind === 'check' && b.name === check) ?? (family === check ? undefined : blocks.find((b) => b.kind === 'check' && b.name.startsWith(family)));
  if (!first) return null;
  const parts = new Set([first]);
  for (const part of parts) {
    for (const [, target] of part.text.matchAll(/\$<TARGET_FILE:([^>]+)>/g)) for (const b of blocks) if (b.kind === 'cxx' && b.name === target) parts.add(b);
    const needs = /\bNEEDS ([\w -]+)/.exec(part.text)?.[1].split(' ') ?? [];
    for (const b of blocks) if (needs.some((need) => new RegExp('\\bSETUP ' + need + '(?![\\w-])').test(b.text))) parts.add(b);
  }
  return [...parts].map((b) => b.text).sort().join('\n');
}

export function stampOf(plant, { cmake, treeOf }) {
  const definition = definitionOf(cmake, plant.check);
  const folders = [...new Set(definition?.match(/\b(?:test|tools)\/[\w-]+/g) ?? [])].sort();
  return folders.length ? JSON.stringify([plant, definition, folders.map((folder) => [folder, treeOf(folder)])]) : null;
}

export function standingResults(plants, now, runs) {
  const taken = new Map();
  for (const { plants: then, at, results, commit } of runs) for (const plant of plants) {
    const name = 'planted: ' + plant.rule, own = results.find((r) => r.name === name), before = then.find((p) => p.rule === plant.rule);
    if (taken.has(name) || !own || !before) continue;
    const stamp = stampOf(plant, now);
    if (stamp && stamp === stampOf(before, at)) taken.set(name, { ...own, commit });
  }
  return [...taken.values()];
}
