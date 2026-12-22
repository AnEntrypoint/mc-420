import sys
from statistics import median

ev = [x.split() for x in open(sys.argv[1] + '/bytes.log')]
press = [int(x[1]) for x in ev if x[0] == 'p'][1]
beats, pos = [], None
for k, t, v in ev:
    if k != 'k':
        continue
    if v == '250':
        pos = -1
    elif v == '248' and pos is not None:
        pos += 1
        if pos % 24 == 0 and int(t) > press + 8e9:
            beats.append(int(t))
leds = [int(x[1]) for x in ev if x[0] == 'l' and int(x[1]) > press + 8e9]
off, j = [], 0
for b in beats:
    near = [t for t in leds if abs(t - (b - 30e6)) < 12e6]
    if near:
        off.append((min(near, key=lambda t: abs(t - (b - 30e6))) - (b - 30e6)) / 1e6)
off.sort()
print('flashes %d of %d beats, ms after the wanted instant: median %.3f p05 %.3f p95 %.3f' % (len(off), len(beats), median(off), off[int(len(off) * 0.05)], off[int(len(off) * 0.95)]))
