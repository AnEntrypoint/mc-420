import collections
import subprocess
import sys

binary, prof = sys.argv[1], sys.argv[2]
offs = [l.rsplit(' ', 1)[1].strip() for l in open(prof) if l.startswith(binary + ' ')]
total = sum(1 for _ in open(prof))
out = subprocess.run(['addr2line', '-e', binary, *offs], capture_output=True, text=True).stdout.split('\n')
hits = collections.Counter(x.split(' (')[0].rsplit('/', 1)[-1] for x in out if x)
only = sys.argv[3] if len(sys.argv) > 3 else ''
for name, n in [h for h in hits.most_common() if only in h[0]][:int(sys.argv[4]) if len(sys.argv) > 4 else 40]:
    print('%5.2f %%  %s' % (100.0 * n / total, name))
