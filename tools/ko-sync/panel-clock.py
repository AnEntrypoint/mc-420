#!/usr/bin/env python3
import bisect
import os
import sys

RATE = 48000
TOGETHER_SAMPLES = 48
SHARE_TOGETHER = 0.98
SILENT_AFTER_LOSS_SECONDS = 5


def rows(render):
    with open(os.path.join(render, 'bytes.log')) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3:
                yield parts[0], int(parts[1]), int(parts[2])


def stream(render, kind):
    return [(at, byte) for k, at, byte in rows(render) if k == kind and at >= 0]


without, with_panel = sys.argv[1], sys.argv[2]
faults = []


def expect(ok, what):
    print('%s %s' % ('ok  ' if ok else 'FAIL', what))
    if not ok:
        faults.append(what)


ko_alone, ko = stream(without, 'K'), stream(with_panel, 'K')
panel = stream(with_panel, 'Q')
shift = max((abs(a[0] - b[0]) for a, b in zip(ko_alone, ko)), default=0)
expect(len(ko) > 1000 and [b for _, b in ko] == [b for _, b in ko_alone] and shift <= 1,
       'the KO hears the same %d bytes with and without the panel, largest shift %d samples' % (len(ko), shift))

ko_ticks = [at for at, byte in ko if byte == 0xF8]
ticks = [at for at, byte in panel if byte == 0xF8]


def nearest(at):
    i = bisect.bisect(ko_ticks, at)
    return min((abs(at - t) for t in ko_ticks[max(0, i - 1):i + 1]), default=RATE)


together = sum(1 for at in ticks if nearest(at) <= TOGETHER_SAMPLES) / max(1, len(ticks))
expect(len(ticks) > 1000 and together >= SHARE_TOGETHER, '%d pulses to the panel, %.2f %% within 1 ms of the KO' % (len(ticks), together * 100))

gaps = [(b - a) / RATE for a, b in zip(ticks, ticks[1:]) if b - a > RATE // 10]
expect(len(gaps) == 1 and gaps[0] >= SILENT_AFTER_LOSS_SECONDS, 'the clock pauses only while the panel is silent: %s s' % gaps)

status = [byte for _, byte in panel]
expect(status.count(0xFB) == 1 and 0xFA not in status and 0xFC not in status, 'one FB for one PLAY, never FA or FC')
starts = [at for at, byte in ko if byte == 0xFA]
for i, (at, byte) in enumerate(panel):
    if byte != 0xF2:
        continue
    pulse = next(a for a, b in panel[i:] if b == 0xF8)
    since = [t for t in ko_ticks if starts and max(s for s in starts if s <= pulse + TOGETHER_SAMPLES) - TOGETHER_SAMPLES <= t <= pulse + TOGETHER_SAMPLES]
    expect((len(since) - 1) % 96 == 0, 'the place at sample %d is on the bar of the KO' % at)

kinds = [value for kind, _, value in rows(with_panel) if kind == 'h']
expect(kinds.count(4) > 100 and kinds.count(2) > 1 and kinds.count(3) > 0, 'the panel was drawn: %d slots, %d pad and %d lamp frames' % (kinds.count(4), kinds.count(2), kinds.count(3)))
missed = sum(1 for kind, _, _ in rows(with_panel) if kind == 'm')
expect(missed == 0, 'no state frame was lost (%d)' % missed)
with open(os.path.join(with_panel, 'aloop.log'), errors='replace') as f:
    log = f.read()
opened, closed = log.count("is the MC-420's panel"), log.count("no longer the MC-420's panel")
expect((opened, closed) in ((2, 1), (2, 2)), 'the session opened %d times and closed %d times' % (opened, closed))
print('KO_PANEL_RIG ' + ('FAIL' if faults else 'PASS'))
sys.exit(1 if faults else 0)
