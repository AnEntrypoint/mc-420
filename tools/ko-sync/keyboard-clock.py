#!/usr/bin/env python3
import bisect
import os
import statistics
import sys

RATE = 48000
PULSES_PER_BEAT = 24
BEAT_PARTS = 1024
STEADY_MILLISECONDS = 1.0
SHARE_STEADY = 0.98
STATES, LOOP, TIME, BEAT = 0x1C, 0x11, 0x10, 0x17


def rows(render):
    with open(os.path.join(render, 'bytes.log')) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3:
                yield parts[0], int(parts[1]), int(parts[2])


def stream(render, kind):
    return [(at, value) for k, at, value in rows(render) if k == kind and at >= 0]


without, linked = sys.argv[1], sys.argv[2]
faults = []


def expect(ok, what):
    print('%s %s' % ('ok  ' if ok else 'FAIL', what))
    if not ok:
        faults.append(what)


ko_alone, ko = stream(without, 'K'), stream(linked, 'K')
shift = max((abs(a[0] - b[0]) for a, b in zip(ko_alone, ko)), default=0)
expect(len(ko) > 1000 and [b for _, b in ko] == [b for _, b in ko_alone] and shift <= 1,
       'the KO hears the same %d bytes with and without the keyboard, largest shift %d samples' % (len(ko), shift))

realtime = [value for kind, _, value in rows(linked) if kind == 'Q']
expect(not realtime, 'the keyboard gets no clock, start or stop, the KO is the only one: %d bytes' % len(realtime))

pulses, beat_of_pulse, count = [], [], None
for at, byte in ko:
    if byte == 0xFA:
        count = 0
    elif byte == 0xF8 and count is not None:
        pulses.append(at)
        beat_of_pulse.append(count / PULSES_PER_BEAT)
        count += 1
beats = stream(linked, 'b')
late = []
for at, parts in beats:
    i = bisect.bisect_right(pulses, at) - 1
    if i < 0 or i + 1 >= len(pulses) or pulses[i + 1] - pulses[i] > RATE // 10:
        continue
    spacing = pulses[i + 1] - pulses[i]
    ko_beat = beat_of_pulse[i] + (at - pulses[i]) / spacing / PULSES_PER_BEAT
    apart = (parts / BEAT_PARTS - ko_beat + 0.5) % 1.0 - 0.5
    late.append(apart * spacing * PULSES_PER_BEAT / RATE * 1000)
middle = statistics.median(late) if late else 0.0
steady = sum(1 for v in late if abs(v - middle) <= STEADY_MILLISECONDS) / max(1, len(late))
expect(len(late) > 60 and steady >= SHARE_STEADY,
       '%d beats told, %.1f %% within %g ms of one place against the KO, which leads by %.1f ms' % (len(late), steady * 100, STEADY_MILLISECONDS, -middle))

told = [value for kind, _, value in rows(linked) if kind == 'h']
expect(bool(told) and told[0] == STATES, 'the states come first')
expect(told.count(LOOP) > 3 and told.count(TIME) > 1, 'loops and time are told: %d and %d messages, %d in all without the beat' % (told.count(LOOP), told.count(TIME), len(told) - told.count(BEAT)))
missed = sum(1 for kind, _, _ in rows(linked) if kind == 'm')
expect(missed == 0, 'no message was lost (%d)' % missed)
with open(os.path.join(linked, 'aloop.log'), errors='replace') as f:
    linked_times = f.read().count('the keyboard and the MC-420 are linked')
expect(linked_times == 2, 'linked %d times: at the start and after ten silent seconds' % linked_times)
print('KO_KEYBOARD_RIG ' + ('FAIL' if faults else 'PASS'))
sys.exit(1 if faults else 0)
