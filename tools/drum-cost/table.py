import re, sys, collections
rows, name = collections.OrderedDict(), None
for line in open(sys.argv[1], errors='replace'):
    m = re.search(r'PART (.*)\|(.*)\|(\d+)', line)
    if m: name = m.groups()
    m = re.match(r'(?:summary|totals): (\d+)', line)
    if m and name:
        rows.setdefault(name[:2], []).append(int(m.group(1))); name = None
for (kit, scene), v in rows.items():
    print(f'{kit:12s} {scene:42s} blocks {len(v)} most {max(v):7d} at {v.index(max(v)):3d}  mean of first 25 {sum(v[:25]) // 25:7d}  mean {sum(v) // len(v):7d}  last {v[-1]}')
