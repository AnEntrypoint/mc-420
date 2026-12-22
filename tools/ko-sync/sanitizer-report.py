#!/usr/bin/env python3
import glob
import os
import re
import sys

kind, out = sys.argv[1], sys.argv[2]
FRAME = re.compile(r'^\s*#(\d+) (?:0x[0-9a-f]+ in )?(.+?)(?: \(| /| <null>|$)')
HEADLINE = re.compile(r'^(?:==\d+==)?(?:ERROR|WARNING): (?:RealtimeSanitizer|ThreadSanitizer): (.*)$')


def reports(text):
    found, current = [], None
    for line in text.splitlines():
        head = HEADLINE.match(line)
        if head:
            current = {'kind': re.sub(r' \(pid=\d+\)', '', head.group(1)), 'lines': [line], 'frames': []}
            found.append(current)
            continue
        if current is None:
            continue
        current['lines'].append(line)
        frame = FRAME.match(line)
        if frame:
            current['frames'].append(frame.group(2))
        if line.startswith('SUMMARY:'):
            current = None
    return found


every = []
for path in sorted(glob.glob(os.path.join(out, 'report*'))):
    with open(path, errors='replace') as f:
        every += reports(f.read())
log = os.path.join(out, 'jam', 'aloop.log')
played = False
exited = False
if os.path.exists(log):
    with open(log, errors='replace') as f:
        text = f.read()
    every += reports(text)
    played = '[vclock] player left' in text
    exited = '[vclock] exit at' in text
unique = {}
for r in every:
    key = (r['kind'], tuple(r['frames'][:4]))
    unique.setdefault(key, [r, 0])[1] += 1
title = {'realtime': 'RTSan', 'thread': 'TSan'}[kind]
lines = ['### %s under the virtual-time jam' % title, '']
jam = os.path.join(out, 'jam.txt')
if os.path.exists(jam):
    with open(jam, errors='replace') as f:
        tail = [l for l in f.read().splitlines() if l.startswith('[vclock]')][-3:]
    lines += ['    ' + l for l in tail] + ['']
if not played:
    lines.append('**The jam did not play to its end** (no "[vclock] player left" line in aloop.log); last lines of the jam:')
    if os.path.exists(jam):
        with open(jam, errors='replace') as f:
            lines += ['    ' + l for l in f.read().splitlines()[-25:]]
    if os.path.exists(log):
        with open(log, errors='replace') as f:
            lines += ['    ' + l for l in f.read().splitlines()[-25:]]
if played and not exited:
    lines.append('**aloop did not exit after the jam** (no "[vclock] exit at" line; the wall timeout killed it); the clock\'s thread report:')
    if os.path.exists(log):
        with open(log, errors='replace') as f:
            lines += ['    ' + l for l in f.read().splitlines() if l.startswith('[vclock]')][-40:]
lines.append('%d report(s), %d distinct' % (len(every), len(unique)))
for (what, frames), (r, count) in sorted(unique.items(), key=lambda item: -item[1][1]):
    lines += ['', '<details><summary>%dx %s at %s</summary>' % (count, what, ' / '.join(frames[:3]) or '?'), '', '```']
    lines += r['lines'][:60]
    lines += ['```', '</details>']
text = '\n'.join(lines) + '\n'
summary = os.environ.get('GITHUB_STEP_SUMMARY')
if summary:
    with open(summary, 'a') as f:
        f.write(text)
print(text)
sys.exit(1 if every or not played or not exited else 0)
