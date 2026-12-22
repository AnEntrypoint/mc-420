#!/usr/bin/env python3
import argparse
import csv
import json
import sys
import wave

import numpy as np
from scipy.signal import butter, sosfilt, sosfiltfilt

parser = argparse.ArgumentParser(description='KO kick against the loop beat, both from one recording')
parser.add_argument('wav')
parser.add_argument('--channel', type=int, default=0)
parser.add_argument('--marker-hz', type=float, default=1000.0)
parser.add_argument('--start', type=float, default=0.0)
parser.add_argument('--seconds', type=float, default=0.0)
parser.add_argument('--settle-beats', type=int, default=8)
parser.add_argument('--max-spread-ms', type=float, default=10.0)
parser.add_argument('--onsets', default='')
args = parser.parse_args()

SHORTEST_BEAT = 0.25
TEMPO_STEP = 0.01
GRID_NEIGHBOURS = 6
MARKER_JUMP_MS = 5.0
ONSET_LEVEL = 0.1


def load():
    w = wave.open(args.wav, 'rb')
    rate, width, channels = w.getframerate(), w.getsampwidth(), w.getnchannels()
    w.setpos(min(w.getnframes(), int(args.start * rate)))
    frames = w.getnframes() - w.tell()
    if args.seconds:
        frames = min(frames, int(args.seconds * rate))
    kind = {2: np.int16, 4: np.int32}[width]
    x = np.frombuffer(w.readframes(frames), kind).reshape(-1, channels)[:, args.channel]
    return x.astype(np.float32) / float(np.iinfo(kind).max), rate


def band(x, rate, low, high):
    return sosfiltfilt(butter(2, [low, high], 'bandpass', fs=rate, output='sos'), x).astype(np.float32)


def causal(x, rate, edges, kind):
    return sosfilt(butter(2, edges, kind, fs=rate, output='sos'), x).astype(np.float32)


def envelope(x, rate, seconds):
    n = max(1, int(seconds * rate))
    total = np.concatenate([[0.0], np.cumsum(np.square(x, dtype=np.float64))])
    left = np.maximum(np.arange(len(x)) - n // 2, 0)
    right = np.minimum(left + n, len(x))
    return np.sqrt((total[right] - total[left]) / n)


def rough_hits(e, rate):
    step = max(1, rate // 1000)
    coarse = e[::step]
    level = np.percentile(coarse, 99.0)
    floor = np.percentile(coarse, 20.0)
    if level < 1e-4 or level < 4.0 * floor:
        return np.array([], dtype=int)
    threshold = floor + 0.3 * (level - floor)
    rises = np.flatnonzero((coarse[1:] >= threshold) & (coarse[:-1] < threshold)) + 1
    hits, last = [], -10 ** 9
    for r in rises:
        if r - last >= SHORTEST_BEAT * 0.8 * 1000:
            hits.append(r * step)
            last = r
    return np.array(hits, dtype=int)


def aligned(x, rate, hits, length, undelayed):
    before, n, reach = int(0.01 * rate), int(length * rate), int(0.012 * rate)
    hits = hits[(hits > before + reach) & (hits < len(x) - n - reach)]
    if len(hits) < 4:
        return np.array([])
    at = hits.astype(np.float64)
    for _ in range(3):
        starts = np.round(at).astype(int) - before
        starts = np.clip(starts, reach, len(x) - n - reach - 1)
        template = np.median(np.stack([x[s:s + n] for s in starts[:: max(1, len(starts) // 200)]]), axis=0)
        template = template / (np.linalg.norm(template) + 1e-12)
        moved = []
        for s in starts:
            c = np.correlate(x[s - reach:s + n + reach], template, 'valid')
            k = int(np.argmax(c))
            shift = float(k)
            if 0 < k < len(c) - 1:
                bend = c[k - 1] - 2.0 * c[k] + c[k + 1]
                if bend < 0:
                    shift += 0.5 * (c[k - 1] - c[k + 1]) / bend
            moved.append(s - reach + shift + before)
        at = np.array(moved)
    starts = np.round(at).astype(int) - before
    starts = starts[(starts > 0) & (starts < len(x) - n)]
    shape = np.abs(np.median(np.stack([undelayed[s:s + n] for s in starts[:: max(1, len(starts) // 200)]]), axis=0))
    return at - before + int(np.argmax(shape > ONSET_LEVEL * shape.max()))


def tempo_segments(marks):
    segments, current = [], [marks[0]]
    for a, b in zip(marks[:-1], marks[1:]):
        gap = b - a
        if len(current) >= 3:
            beat = float(np.median(np.diff(current[-9:])))
            beats = round(gap / beat)
            if beats < 1 or beats > 4 or abs(gap / beats / beat - 1.0) > TEMPO_STEP * 2:
                follows_pause = round((current[-1] - current[-2]) / beat) >= 2
                carried = [current.pop()] if follows_pause else []
                segments.append(np.array(current))
                current = carried
        current.append(b)
    segments.append(np.array(current))
    return [s for s in segments if len(s) >= 6]


def beat_grid(marks):
    beat = float(np.median(np.diff(marks)))
    index = np.concatenate([[0], np.cumsum(np.maximum(1, np.round(np.diff(marks) / beat)))]).astype(int)
    smooth = np.empty(len(marks))
    for i in range(len(marks)):
        a, b = max(0, i - GRID_NEIGHBOURS), min(len(marks), i + GRID_NEIGHBOURS + 1)
        k, t = index[a:b], marks[a:b]
        pairs = np.triu_indices(len(k), 1)
        slope = np.median((t[pairs[1]] - t[pairs[0]]) / (k[pairs[1]] - k[pairs[0]]))
        smooth[i] = np.median(t - slope * (k - index[i]))
    every = np.arange(index[0], index[-1] + 1)
    return every, np.interp(every, index, smooth), marks - smooth


def judge(segment, kicks, snap, rate, number, rows):
    every, grid, marker_error = beat_grid(segment)
    beat = float(np.median(np.diff(grid)))
    inside = np.flatnonzero((kicks > grid[0] - beat / 2) & (kicks < grid[-1] + beat / 2))
    offsets = np.full(len(every), np.nan)
    crack = np.full(len(every), np.nan)
    extra = 0
    for i in inside:
        k = int(np.argmin(np.abs(grid - kicks[i])))
        off = (kicks[i] - grid[k]) / rate * 1000.0
        if np.isnan(offsets[k]):
            offsets[k], crack[k] = off, snap[i]
        else:
            extra += 1
            if abs(off) < abs(offsets[k]):
                offsets[k], crack[k] = off, snap[i]
    heard = ~np.isnan(offsets)
    out = {'segment': number, 'from_s': round(args.start + grid[0] / rate, 2), 'beats': int(len(every)), 'bpm': round(60.0 * rate / beat, 3),
           'kicks': int(heard.sum()), 'missing_kicks': int((~heard).sum()), 'extra_kicks': extra,
           'worst_marker_step_ms': round(float(np.max(np.abs(marker_error))) / rate * 1000.0, 2)}
    for k in range(len(every)):
        rows.append([number, int(every[k]), round(args.start + grid[k] / rate, 6), '' if not heard[k] else round(offsets[k], 3)])
    late = heard & (np.arange(len(every)) >= args.settle_beats)
    if late.sum() < 4:
        out['too_short_to_judge'] = True
        return out
    settled = offsets[late]
    middle = float(np.median(settled))
    spread = np.abs(settled - middle)
    near = np.abs(offsets - middle) <= args.max_spread_ms
    stable = len(every)
    for k in range(len(every) - 1, -1, -1):
        if heard[k] and not near[k]:
            break
        stable = k
        if k < args.settle_beats and not heard[k]:
            continue
    out.update({'offset_ms': round(middle, 3), 'spread_p50_ms': round(float(np.percentile(spread, 50)), 3),
                'spread_p95_ms': round(float(np.percentile(spread, 95)), 3), 'spread_worst_ms': round(float(spread.max()), 3),
                'beats_until_in_place': int(stable) if stable < len(every) else None,
                'missing_after_settling': int((~heard[args.settle_beats:]).sum())})
    if (every[late][-1] - every[late][0]) * beat / rate >= 60.0:
        hours = grid[late] / rate / 3600.0
        out['slope_ms_per_hour'] = round(float(np.polyfit(hours, settled, 1)[0]), 2)
    parity = np.array([np.nanmedian(crack[k:k + 8][(every[k:k + 8] % 2) == 1]) - np.nanmedian(crack[k:k + 8][(every[k:k + 8] % 2) == 0])
                       if heard[k:k + 8].sum() == 8 else np.nan for k in range(args.settle_beats, max(args.settle_beats, len(every) - 7), 2)])
    signs = np.sign(parity[~np.isnan(parity) & (np.abs(np.nan_to_num(parity)) > 0.25 * np.nanmax(np.abs(crack)))])
    out['snare_heard'] = bool(len(signs) > 0)
    out['one_beat_slips'] = int(np.count_nonzero(np.diff(signs))) if len(signs) else None
    return out


x, rate = load()
low = band(x, rate, 35.0, 140.0)
tone = band(x, rate, args.marker_hz * 0.93, args.marker_hz * 1.07)
crisp = envelope(band(x, rate, 1500.0, 6000.0), rate, 0.06)
kicks = aligned(low, rate, rough_hits(envelope(low, rate, 0.012), rate), 0.08, causal(x, rate, 300.0, 'lowpass'))
marks = aligned(tone, rate, rough_hits(envelope(tone, rate, 0.012), rate), 0.05, causal(x, rate, 700.0, 'highpass'))
if len(kicks) == 0 or len(marks) < 6:
    print(json.dumps({'verdict': 'NOT_MEASURED', 'kicks': len(kicks), 'markers': len(marks)}))
    sys.exit(2)
snap = crisp[np.clip((kicks + 0.04 * rate).astype(int), 0, len(crisp) - 1)]
rows = []
segments = [judge(s, kicks, snap, rate, n, rows) for n, s in enumerate(tempo_segments(marks))]
judged = [s for s in segments if 'offset_ms' in s]
faults = []
for s in judged:
    where = 'segment %d' % s['segment']
    if s['spread_worst_ms'] > args.max_spread_ms:
        faults.append('%s: a kick is %.1f ms from its usual place' % (where, s['spread_worst_ms']))
    if s['missing_after_settling']:
        faults.append('%s: %d kicks missing' % (where, s['missing_after_settling']))
    if s['one_beat_slips']:
        faults.append('%s: the snare changed beats %d times' % (where, s['one_beat_slips']))
    if s['worst_marker_step_ms'] > MARKER_JUMP_MS:
        faults.append('%s: the loop marker itself moved %.1f ms' % (where, s['worst_marker_step_ms']))
if args.onsets:
    with open(args.onsets, 'w', newline='') as f:
        csv.writer(f).writerows([['segment', 'beat', 'loop_beat_s', 'kick_minus_beat_ms']] + rows)
print(json.dumps({'verdict': 'NOT_MEASURED' if not judged else 'FAIL' if faults else 'PASS', 'faults': faults,
                  'blind_to': 'slips of a multiple of two beats: count kicks against MIDI clocks for those', 'segments': segments}, indent=1))
sys.exit(2 if not judged else 1 if faults else 0)
