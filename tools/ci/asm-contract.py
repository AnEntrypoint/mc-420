import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HEADER = re.compile(r'^[0-9a-f]+ <(.+)>:$')
BRANCH = re.compile(r'\t(?:bl|b)\s+(?:0x)?[0-9a-f]+ <(.+?)(?:\+0x[0-9a-f]+)?>\s*$')
QUAD = re.compile(r'^__\w*tf\w*(@plt)?$')
OUTLINE_ATOMIC = re.compile(r'^__aarch64_(cas|swp|ld)')
LONG_DOUBLE_LIBM = re.compile(r'^(sin|cos|tan|exp|exp2|log|log2|log10|pow|sqrt|tanh|atan|atan2|fmod|floor|ceil|fabs)l(@plt)?$')
LIBM = re.compile(r'^((?:pow|tan|sin|cos|exp|exp2|exp10|log|log2|log10|tanh|sinh|cosh|asin|acos|atan|atan2|fmod|sincos|cbrt)f?)(@plt)?$')
NEON_FMLA = re.compile(r'\tfmla\s+v\d+\.4s')


def functions(binary, objdump):
    text = subprocess.run([objdump, '-d', '--no-show-raw-insn', '--demangle', binary], check=True, capture_output=True, text=True).stdout
    calls, fmla, libm, name = {}, {}, {}, None
    for line in text.splitlines():
        header = HEADER.match(line)
        if header:
            name = header.group(1)
            calls.setdefault(name, set())
            continue
        if name is None:
            continue
        branch = BRANCH.search(line)
        if branch and branch.group(1) != name:
            calls[name].add(branch.group(1))
            wanted = LIBM.match(branch.group(1))
            if wanted:
                sites = libm.setdefault(name, {})
                sites[wanted.group(1)] = sites.get(wanted.group(1), 0) + 1
        if NEON_FMLA.search(line):
            fmla[name] = fmla.get(name, 0) + 1
    return calls, fmla, libm


def reached_from(calls, root, not_followed):
    came_from, waiting = {root: None}, [root]
    while waiting:
        caller = waiting.pop()
        for callee in calls.get(caller, ()):
            if callee not in came_from and not callee.startswith(not_followed):
                came_from[callee] = caller
                waiting.append(callee)
    return came_from


def path_to(came_from, name):
    path = []
    while name is not None:
        path.append(name[:80])
        name = came_from[name]
    return ' <- '.join(path)


def text_bytes(binary, readelf):
    for line in subprocess.run([readelf, '-SW', binary], check=True, capture_output=True, text=True).stdout.splitlines():
        words = line.split(']')[-1].split()
        if words and words[0] == '.text':
            return int(words[4], 16)
    raise SystemExit('no .text section')


binary = sys.argv[1]
objdump = os.environ.get('OBJDUMP', 'objdump')
readelf = os.environ.get('READELF', 'readelf')
with open(os.path.join(HERE, 'asm-contract.json')) as f:
    contract = json.load(f)
calls, fmla, libm = functions(binary, objdump)
failures = []


def check(what, good, detail=''):
    print(('ok   ' if good else 'FAIL ') + what + (': ' + detail if detail else ''))
    if not good:
        failures.append(what)


atomics = sorted({c for callees in calls.values() for c in callees if OUTLINE_ATOMIC.match(c)})
check('no outline atomics', not atomics, ', '.join(atomics[:5]))
for prefix in contract['roots']:
    roots = [name for name in calls if name.startswith(prefix)]
    check('root ' + prefix + ' is in the binary', bool(roots))
    for root in roots[:1]:
        came_from = reached_from(calls, root, tuple(contract['never_run_by_aloop']))
        slow = sorted(n for n in came_from if QUAD.match(n) or LONG_DOUBLE_LIBM.match(n))
        check('no software quad or long double libm in the %d functions %s calls directly or through others' % (len(came_from) - 1, prefix), not slow,
              '; '.join(path_to(came_from, n) for n in slow[:4]))
        vector = sum(fmla.get(n, 0) for n in came_from)
        check('NEON fmla over 4 floats under ' + prefix, vector >= contract['roots'][prefix], '%d, at least %d' % (vector, contract['roots'][prefix]))
for prefix, allowed in contract['libm_call_sites'].items():
    found = [name for name in calls if name.startswith(prefix)]
    check(prefix + ') is in the binary', bool(found))
    for name in found:
        over = {f: n for f, n in libm.get(name, {}).items() if n > allowed.get(f, 0)}
        check('libm call sites in ' + name[:60] + ' are the listed ones', not over, ', '.join('%s %d, listed %d' % (f, n, allowed.get(f, 0)) for f, n in sorted(over.items())))
size = text_bytes(binary, readelf)
limit = contract['text_bytes'] * (1 + contract['text_growth_percent'] / 100)
check('.text stays within %d %% of tools/ci/asm-contract.json' % contract['text_growth_percent'], size <= limit, '%d bytes, budget %d' % (size, contract['text_bytes']))
sys.exit(1 if failures else 0)
