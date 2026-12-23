import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
T = sys.argv[1]
sys.path.insert(0, HERE)
import ledger

FIELDS = len(ledger.GRID_FIELDS)
SP = ledger.GRID_FIELDS.index('sp')
failures = []


def check(what, good):
    print(('ok   ' if good else 'FAIL ') + what)
    if not good:
        failures.append(what)


def render(name, grid, saved):
    path = os.path.join(T, name)
    os.makedirs(path, exist_ok=True)
    with open(os.path.join(path, 'render.json'), 'w') as f:
        json.dump({'output': None, 'saved': {s: {'sha256': h} for s, h in saved.items()}, 'grid': grid, 'moves': [], 'clock': []}, f)
    return path


def entries(name, value):
    path = os.path.join(T, name)
    with open(path, 'w') as f:
        json.dump(value, f)
    return path


def judge(base, head, named, named_at_base=()):
    r = subprocess.run([sys.executable, os.path.join(HERE, 'ledger.py'), 'compare', base, head, '--gate',
                        '--intended', entries('intended.json', list(named)), '--intended-at-base', entries('at-base.json', list(named_at_base))],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


grid = [[row] * FIELDS for row in range(6)]
moved = [list(r) for r in grid]
moved[0][SP] = 99
moved_more = [list(r) for r in moved]
moved_more[4][SP] = 98
kept = {'song/performance.json': 'a'}
base = render('base', grid, kept)
head = render('head', moved, kept)
name = {'item': 'loop grid', 'rows': '0', 'fields': 'sp', 'reason': 'telemetry shows its defaults before the first block'}

code, text = judge(base, base, [])
check('equal renders pass', code == 0)
code, text = judge(base, head, [])
check('an unnamed row is red and the run prints the entry to add', code == 1 and '{"item": "loop grid", "rows": "0", "fields": "sp"' in text)
code, text = judge(base, head, [name])
check('a named row passes and the run shows it with its reason', code == 0 and 'no, intended' in text and name['reason'] in text)
code, text = judge(base, head, [name], [name])
check('the same entry already at the base excuses nothing', code == 1)
code, text = judge(base, render('more', moved_more, kept), [name])
check('one more differing row than named is red', code == 1 and '"rows": "0,4"' in text)
code, text = judge(base, render('field', [[7] + r[1:] if i == 0 else r for i, r in enumerate(moved)], kept), [name])
check('one more differing field than named is red', code == 1)
code, text = judge(base, render('file', moved, {'song/performance.json': 'b'}), [name])
check('another item than the named one is red', code == 1 and 'saved song/performance.json bytes' in text)
code, text = judge(base, render('new-file', grid, {**kept, 'song/extra.bin': 'c'}), [{'item': 'saved file names', 'rows': 'song/extra.bin', 'reason': 'a new file'}])
check('a named new file passes', code == 0)
code, text = judge(base, head, [{'item': 'loop grid', 'rows': '0', 'fields': 'sp', 'reason': ' '}])
check('an entry without a reason is refused', code != 0)
sys.exit(1 if failures else 0)
