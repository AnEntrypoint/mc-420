import json
import sys
from statistics import median

d = sys.argv[1]
ev = [(k, int(t), int(v)) for k, t, v in (line.split() for line in open(d + '/bytes.log') if len(line.split()) == 3)]
ko = [(t, v) for k, t, v in ev if k == 'k']
clicks = [(t, v) for k, t, v in ev if k == 'a']
live = {v: [t for k, t, x in ev if k == 'i' and x == v] for v in (1, 2)}
press = [t for k, t, v in ev if k == 'p']


def pct(v, q):
    return sorted(v)[min(len(v) - 1, int(q * len(v)))] if v else None


msgs, i = [], 0
while i < len(ko):
    t, b = ko[i]
    if b == 0xF2 and i + 2 < len(ko):
        msgs.append((t, 'spp', ko[i + 1][1] | ko[i + 2][1] << 7))
        i += 3
        continue
    msgs.append((t, {0xF8: 'tick', 0xFA: 'start', 0xFC: 'stop', 0xFB: 'cont'}.get(b, '?'), b))
    i += 1


def follower(applies_spp):
    pos, running, out = 0, False, []
    pending = False
    for t, kind, v in msgs:
        if kind == 'start':
            pos, running, pending = 0, True, True
        elif kind == 'cont':
            running, pending = True, True
        elif kind == 'stop':
            running = False
        elif kind == 'spp' and applies_spp:
            pos, pending = v * 6, True
        elif kind == 'tick' and running:
            if pending:
                pending = False
            else:
                pos += 1
            out.append((t, pos))
    return out


probes = live[2]
taken = set()
latency = []
for p in probes:
    near = [c for c in clicks if 0 <= c[0] - p < 200e6 and c[1] < 4500]
    if near:
        latency.append((p, (near[0][0] - p) / 1e6))
        taken.add(near[0][0])
loop = [t for t, v in clicks if t not in taken and press and len(press) > 1 and t > press[1] + 3e9]
take_ns = (press[1] - press[0]) if len(press) > 1 else 0
if len(loop) > 2 and take_ns:
    base = loop[0]
    grid, last = [base], base
    for t in loop[1:]:
        n = round((t - last) / take_ns)
        if n >= 1 and abs((t - last) - n * take_ns) < 0.12 * take_ns:
            grid.append(t)
            last = t
    loop = grid


def displacement(positions, beats):
    span = beats * 24
    out, j = [], 0
    for t in loop:
        while j + 1 < len(positions) and positions[j + 1][0] <= t:
            j += 1
        if j + 1 >= len(positions) or positions[j][0] > t:
            continue
        a, b = positions[j], positions[j + 1]
        frac = (t - a[0]) / max(1, b[0] - a[0])
        out.append((t, (a[1] + min(1.0, frac)) % span))
    if not out:
        return None
    ref = out[0][1]
    ms = 60000.0 / bpm / 24.0
    wrapped = [(t, ((p - ref + span / 2) % span - span / 2) * ms) for t, p in out]
    return wrapped


ticks = [t for t, k, _ in msgs if k == 'tick']
after = [t for t in ticks if len(press) > 1 and t > press[1] + 2e9]
iv = [(b - a) / 1e6 for a, b in zip(after, after[1:])]
nominal = median(iv) if iv else 0.0
bpm = 60000.0 / (nominal * 24) if nominal else 120.0
beats = max(1, round(take_ns / 1e9 * bpm / 60)) if take_ns else 4
res = {
    'minutes': round((ko[-1][0] - ko[0][0]) / 6e10, 1) if ko else 0, 'bpm': round(bpm, 3), 'loop_beats': beats,
    'ticks': len(ticks), 'tick_ms': {'nominal': round(nominal, 3), 'p01': pct(iv, 0.01), 'p99': pct(iv, 0.99), 'min': min(iv, default=None), 'max': max(iv, default=None)},
    'burst_ticks': sum(x < 0.5 * nominal for x in iv),
    'starts': sum(k == 'start' for _, k, _ in msgs), 'stops': sum(k == 'stop' for _, k, _ in msgs),
    'spp_while_running': 0, 'xruns': sum(k == 'x' for k, _, _ in ev), 'loop_clicks': len(loop), 'latency_probes': len(latency),
}
running = False
for _, k, _ in msgs:
    if k == 'start':
        running = True
    elif k == 'stop':
        running = False
    elif k == 'spp' and running:
        res['spp_while_running'] += 1
ok = len(loop) > 5 and bool(ticks)
for name, spp in (('ignores_spp', False), ('applies_spp', True)):
    w = displacement(follower(spp), beats)
    if not w:
        ok = False
        continue
    t0 = w[0][0]
    minutes = {}
    for t, x in w:
        minutes.setdefault(int((t - t0) / 6e10), []).append(x)
    res['displacement_ms_' + name] = {'last': round(w[-1][1], 2), 'worst': round(max(w, key=lambda r: abs(r[1]))[1], 2), 'per_minute': [round(median(v), 2) for v in minutes.values()]}
if latency:
    m = {}
    for t, x in latency:
        m.setdefault(int((t - latency[0][0]) / 6e10), []).append(x)
    res['latency_ms'] = {'min': round(min(x for _, x in latency), 2), 'max': round(max(x for _, x in latency), 2), 'per_minute': [round(median(v), 2) for v in m.values()]}
limit = 5.0
fails = [k for k in ('displacement_ms_ignores_spp', 'displacement_ms_applies_spp') if k in res and max(abs(x) for x in res[k]['per_minute']) > limit]
fails += [k for k in ('burst_ticks', 'spp_while_running') if res[k]]
if latency and res['latency_ms']['per_minute'][-1] - res['latency_ms']['per_minute'][0] > 1.4:
    fails.append('latency_growth')
res['verdict'] = 'INVALID' if not ok else 'PASS' if not fails else 'FAIL ' + ' '.join(fails)
json.dump(res, open(d + '/report.json', 'w'))
print(json.dumps(res))
