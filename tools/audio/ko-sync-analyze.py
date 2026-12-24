#!/usr/bin/env python3
import json
import sys
import wave

import numpy as np

RATE = 48000
BLIP_HZ = 440 * 2 ** ((97 - 69) / 12)
BLIP_BAND = (BLIP_HZ - 40, BLIP_HZ + 40)
KO_BAND = (30, 250)
CHUNK_S = 20
OVERLAP_S = 1
LIKE_ITSELF = 0.9
REACH_MS = 20
LEAST_PASSES = 8
ROUNDS_OF_AVERAGING = 3
QUIETEST_BEAT = 0.1


def band(x, low, high):
    out = np.zeros(len(x))
    step, over = CHUNK_S * RATE, OVERLAP_S * RATE
    for a in range(0, len(x), step):
        b, e = max(0, a - over), min(len(x), a + step + over)
        spectrum = np.fft.rfft(x[b:e])
        f = np.fft.rfftfreq(e - b, 1.0 / RATE)
        spectrum[(f < low) | (f > high)] = 0.0
        part = np.fft.irfft(spectrum, e - b)
        out[a:min(a + step, len(x))] = part[a - b:a - b + min(step, len(x) - a)]
    return out


def lag(window, template):
    reach = REACH_MS * RATE // 1000
    size = len(template)
    if len(window) != size + 2 * reach:
        return None
    n = 1 << int(np.ceil(np.log2(len(window) + size)))
    product = np.fft.irfft(np.fft.rfft(window, n) * np.conj(np.fft.rfft(template, n)), n)[:2 * reach + 1]
    running = np.concatenate(([0.0], np.cumsum(window ** 2)))
    alike = product / (np.sqrt((running[size:] - running[:-size])[:2 * reach + 1] * (template ** 2).sum()) + 1e-12)
    k = int(np.argmax(alike))
    part = 0.0
    if 0 < k < 2 * reach:
        a, b, c = alike[k - 1:k + 2]
        part = 0.5 * (a - c) / (a - 2 * b + c) if a - 2 * b + c else 0.0
    return 1000.0 * (k + part - reach) / RATE, float(alike[k])


def blips(x, first, last, loop):
    tone = np.abs(band(x, *BLIP_BAND))
    smooth = np.convolve(tone, np.ones(96) / 96, 'same')
    found = []
    at = first
    while at < last - loop:
        size = int((loop if not found else 0.3) * RATE)
        a = int(at * RATE) - (0 if not found else size // 2)
        part = smooth[max(0, a):a + size]
        if len(part) < size:
            break
        peak = float(part.max())
        up = np.flatnonzero(part > 0.4 * peak)
        found.append((max(0, a) + int(up[0])) / RATE)
        at = found[-1] + loop
    return found


def moved(low, start, size, ms):
    at = start + ms * RATE / 1000.0
    whole = int(np.floor(at))
    part = at - whole
    return (1 - part) * low[whole:whole + size] + part * low[whole + 1:whole + 1 + size]


def lags_of_one_beat(low, starts, size):
    reach = REACH_MS * RATE // 1000
    template = low[starts[0]:starts[0] + size]
    for _ in range(ROUNDS_OF_AVERAGING):
        read = [lag(low[s - reach:s + size + reach], template) for s in starts]
        alike = [moved(low, s, size, ms) for s, (ms, likeness) in zip(starts, read) if likeness >= LIKE_ITSELF]
        if len(alike) < len(starts) // 2:
            break
        template = np.mean(alike, axis=0)
    return read, float(np.sqrt((template ** 2).mean()))


def judge(x, cap_start, played, together, apart):
    beats, loop = int(played['s']['beats']), played['s']['length'] / RATE
    first, last = (together['t'] - cap_start) / 1000.0, (apart['t'] - cap_start) / 1000.0
    marks = blips(x, first, last, loop)
    if beats < 1 or len(marks) < LEAST_PASSES:
        return {'verdict': 'NOT_MEASURED', 'why': 'the loop is not heard'}
    low = band(x, *KO_BAND)
    beat = loop / beats
    size, room = int(beat * RATE), 2 * REACH_MS * RATE // 1000
    places = []
    for b in range(beats):
        starts = [s for s in (int((m + b * beat) * RATE) for m in marks) if s >= room and s + size + room < len(low)]
        places.append((starts, *lags_of_one_beat(low, starts, size)))
    loudest = max(level for _, _, level in places)
    if loudest < 1e-5:
        return {'verdict': 'NOT_MEASURED', 'why': 'the KO is not heard'}
    t, ms, asked = [], [], 0
    for starts, read, level in places:
        if level < QUIETEST_BEAT * loudest:
            continue
        asked += len(starts)
        kept = [(s / RATE - first, late) for s, (late, likeness) in zip(starts, read) if likeness >= LIKE_ITSELF]
        middle = np.median([late for _, late in kept]) if kept else 0.0
        t += [at for at, _ in kept]
        ms += [late - middle for _, late in kept]
    if len(ms) < max(LEAST_PASSES, asked // 2):
        return {'verdict': 'NOT_MEASURED', 'why': 'only %d of %d beats sound like the KO alone' % (len(ms), asked)}
    t, ms = np.array(t), np.array(ms)
    slope = np.polyfit(t, ms, 1)[0]
    seconds = float(t.max() - t.min())
    return {'verdict': 'MEASURED', 'beats': asked, 'left_out': asked - len(ms), 'seconds': round(seconds, 1), 'drift_ms': round(float(slope * seconds), 2),
            'within_ms_95': round(float(np.quantile(np.abs(ms), 0.95)), 2), 'furthest_ms': round(float(np.abs(ms).max()), 2)}


def main():
    folder = sys.argv[1]
    events = [json.loads(line) for line in open(folder + '/events.jsonl')]
    meta = json.load(open(folder + '/meta.json'))
    with wave.open(folder + '/cap.wav') as w:
        x = np.frombuffer(w.readframes(w.getnframes()), np.int32).reshape(-1, w.getnchannels())[:, 0].astype(np.float64) / 2 ** 31
    of = lambda tag: next((e for e in events if e['tag'] == tag), None)
    played, together, apart = of('played'), of('together'), of('apart')
    if not (played and together and apart and played['s'] and played['s']['length'] > 1000):
        print(json.dumps({'verdict': 'NOT_MEASURED', 'why': 'the take did not end'}))
        return
    said = judge(x, meta['capStart'], played, together, apart)
    before, after = together.get('s') or {}, apart.get('s') or {}
    print(json.dumps({**said, 'xruns': after.get('xruns', 0) - before.get('xruns', 0), 'silent_gaps': after.get('gaps', 0) - before.get('gaps', 0)}))


main()
