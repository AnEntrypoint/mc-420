#!/usr/bin/env python3
import bisect
import collections
import math
import mmap
import struct
import sys

HEAD = struct.Struct('<8s4IQ32x')
RECORD = struct.Struct('<IHBB8s')
TOUCH, COMMAND_SENT, HANDLED, COMMAND_TAKEN, FRAMES_LOST, BLOCK, STATE_SUM, MOMENT = 4, 6, 7, 32, 35, 64, 65, 66
RAW_MICROS = 0
SOUND_ALIKE_DB = 0.01
Record = collections.namedtuple('Record', 'frame kind source said')


class NotAFlight(Exception):
    pass


def read(path):
    with open(path, 'rb') as f:
        data = f.read()
    if len(data) < HEAD.size:
        raise NotAFlight(path + ' is too short for a flight record')
    magic, version, capacity, rate, size, written = HEAD.unpack_from(data)
    if magic != b'MC420FLT' or version != 1 or size != RECORD.size or len(data) != HEAD.size + capacity * size:
        raise NotAFlight(path + ' is no flight record of this version')
    kept = []
    for i in range(max(0, written - capacity), written):
        low, high, kind, source, said = RECORD.unpack_from(data, HEAD.size + (i % capacity) * size)
        kept.append(Record(high << 32 | low, kind, source, said))
    return rate, written <= capacity, kept


class LiveRing:
    def __init__(self, path):
        self.file = open(path, 'rb')
        self.data = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)

    def newest_frame(self, kind):
        _, _, capacity, _, size, written = HEAD.unpack_from(self.data)
        for i in range(written - 1, max(0, written - capacity) - 1, -1):
            low, high, found, _, _ = RECORD.unpack_from(self.data, HEAD.size + (i % capacity) * size)
            if found == kind:
                return high << 32 | low
        return None


def micros_of(record):
    return struct.unpack('<q', record.said)[0]


def moments(records):
    return [(r.frame, micros_of(r)) for r in records if r.kind == MOMENT and r.source == RAW_MICROS]


def frame_at(marks, micros, rate):
    frame, moment = marks[max(0, bisect.bisect_right(marks, micros, key=lambda m: m[1]) - 1)]
    return frame + (micros - moment) * rate * 1e-6


def touches(records):
    waiting, found = [], []
    for r in records:
        if r.kind == TOUCH:
            waiting.append(r)
        elif r.kind == HANDLED and waiting:
            found += [(micros_of(r), t.source, bytes(t.said[:4]), t.frame) for t in waiting]
            waiting = []
    return found


def sums(records):
    return [(r.frame,) + struct.unpack('<If', r.said) for r in records if r.kind == STATE_SUM]


def block_times(said):
    packed = int.from_bytes(said, 'little')
    return {'work': packed & 8191, 'cpu': packed >> 13 & 8191, 'late': packed >> 26 & 8191, 'presses': packed >> 39 & 65535, 'marks': packed >> 55 & 511}


def decibels_apart(a, b):
    return abs(20 * math.log10((a + 1e-9) / (b + 1e-9)))


def compare(first, second):
    a, b = sums(first), sums(second)
    seconds = min(len(a), len(b))
    if not seconds:
        return 0, 'no second to compare', None
    sound = None
    for i in range(seconds):
        if a[i][0] != b[i][0] or a[i][1] != b[i][1]:
            return i, 'second %d (frame %d): the loops stand elsewhere (played %s, replayed %s)' % (i + 1, a[i][0], a[i][1:], b[i][1:]), sound
        if sound is None and decibels_apart(a[i][2], b[i][2]) > SOUND_ALIKE_DB:
            sound = i + 1
    return seconds, None, sound


def main():
    if len(sys.argv) != 3:
        print('usage: flight.py <blocks ring> <blocks ring of the replay>')
        return 2
    (_, _, first), (_, _, second) = read(sys.argv[1]), read(sys.argv[2])
    same, where, sound = compare(first, second)
    if where:
        print('DIFFERENT after %d equal seconds, %s' % (same, where))
        return 1
    if sound is not None:
        print('DIFFERENT after %d equal seconds, the level of the sound differs from second %d' % (same, sound))
        return 1
    print('SAME: the loops stand alike in all %d seconds; the level of the sound too' % same)
    return 0


if __name__ == '__main__':
    sys.exit(main())
