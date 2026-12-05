import gzip, sys, collections
inflight = 0
submitted = {}
last = None
last_done = None
urbs = 0
rows = []
by_depth = collections.Counter()
gapped = collections.Counter()
for line in gzip.open(sys.argv[1], 'rt'):
    p = line.split()
    if len(p) < 5:
        continue
    tag, ts, kind, status, packets = p[0], int(p[1]), p[2], p[3].split(':'), int(p[4])
    if kind == 'S':
        submitted[tag] = (inflight, ts, ts - last_done if last_done else None)
        inflight += 1
    elif kind == 'C':
        inflight = max(0, inflight - 1)
        start = int(status[2])
        info = submitted.pop(tag, None)
        if last is not None and info is not None:
            gap = start - last - packets
            while gap > 8192:
                gap -= 16384
            while gap < -8192:
                gap += 16384
            urbs += 1
            depth = min(info[0], 8)
            by_depth[depth] += 1
            if gap > 0:
                gapped[depth] += 1
                rows.append((ts, gap, packets, info[0], ts - info[1], info[2]))
        last = start
        last_done = ts
skipped = sum(r[1] for r in rows)
print('urbs', urbs, 'gaps', len(rows), 'skipped_frames', skipped)
for d in sorted(by_depth):
    print('urbs_queued_at_submit', d, 'urbs', by_depth[d], 'gapped', gapped[d])
sizes = collections.Counter(min(r[1], 50) for r in rows)
print('gap sizes', sorted(sizes.items())[:30])
for r in rows[:12]:
    print('gap at us', r[0], 'frames', r[1], 'packets', r[2], 'queued_at_submit', r[3], 'submit_to_complete_us', r[4], 'since_previous_completion_at_submit_us', r[5])
