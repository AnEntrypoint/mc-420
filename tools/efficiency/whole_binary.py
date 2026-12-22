import glob
import os
import re
import sys

BLOCKS_PER_SECOND = 48000 / 64
AUDIO_THREAD = 'aloop::worker(void*)'
PLAYED = re.compile(r'\[vclock\] exit at ([0-9.]+)')

out = sys.argv[1]
with open(os.path.join(out, 'jam', 'aloop.log'), errors='replace') as f:
    log = f.read()
played = PLAYED.search(log)
if not played:
    sys.exit('the jam did not reach its end; last lines:\n' + '\n'.join(log.splitlines()[-25:]))
blocks = float(played.group(1)) * BLOCKS_PER_SECOND
rows = []
for path in glob.glob(os.path.join(out, 'callgrind.*')):
    total, audio = 0, False
    with open(path, errors='replace') as f:
        for line in f:
            if line.startswith(('summary:', 'totals:')):
                total = max(total, int(line.split()[1]))
            elif AUDIO_THREAD in line:
                audio = True
    if total:
        rows.append((total / blocks, 'audio thread' if audio else 'other thread', os.path.basename(path)))
if not any(kind == 'audio thread' for _, kind, _ in rows):
    sys.exit('no thread ran %s; is the binary stripped?' % AUDIO_THREAD)
print('thread\tinstructions_per_block\tfile')
for value, kind, name in sorted(rows, reverse=True):
    print('%s\t%.0f\t%s' % (kind, value, name))
print('whole process\t%.0f\t%.0f blocks' % (sum(r[0] for r in rows), blocks))
