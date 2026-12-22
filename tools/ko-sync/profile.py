import bisect
import collections
import subprocess
import sys

by_file = collections.defaultdict(list)
for line in open(sys.argv[1]):
    name, off = line.rsplit(' ', 1)
    by_file[name].append(int(off, 16))
total = sum(map(len, by_file.values()))
hits = collections.Counter()
for name, offs in by_file.items():
    syms = []
    if name != '?':
        for flags in (['-C', '--defined-only'], ['-C', '-D', '--defined-only']):
            out = subprocess.run(['nm', *flags, name], capture_output=True, text=True).stdout
            for s in out.splitlines():
                p = s.split(' ', 2)
                if len(p) == 3 and p[1] in 'tTwWi':
                    syms.append((int(p[0], 16), p[2]))
    syms.sort()
    keys = [s[0] for s in syms]
    for o in offs:
        i = bisect.bisect_right(keys, o) - 1
        hits[(syms[i][1][:90] if i >= 0 else '?') + '  [' + name.rsplit('/', 1)[-1] + ']'] += 1
print('%d samples, %.2f s of thread CPU' % (total, total * 0.00025))
for name, n in hits.most_common(int(sys.argv[2]) if len(sys.argv) > 2 else 25):
    print('%5.1f %%  %s' % (100.0 * n / total, name))
