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
LIKE_ITSELF = 0.8
REACH_MS = 20
LEAST_PASSES = 8
TEMPLATE_PASSES = 7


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


def judge(x, cap_start, played, together, apart):
    loop = played['s']['length'] / RATE
    first, last = (together['t'] - cap_start) / 1000.0, (apart['t'] - cap_start) / 1000.0
    marks = blips(x, first, last, loop)
    if len(marks) < LEAST_PASSES:
        return {'verdict': 'NOT_MEASURED', 'why': 'the loop is not heard'}
    low = band(x, *KO_BAND)
    size, reach = int(0.95 * loop * RATE), REACH_MS * RATE // 1000
    starts = [int(m * RATE) for m in marks if int(m * RATE) - reach >= 0 and int(m * RATE) + size + reach <= len(low)]
    template = np.median([low[s:s + size] for s in starts[:TEMPLATE_PASSES]], axis=0)
    if np.sqrt((template ** 2).mean()) < 1e-5:
        return {'verdict': 'NOT_MEASURED', 'why': 'the KO is not heard'}
    read = [(s / RATE - first, *lag(low[s - reach:s + size + reach], template)) for s in starts]
    good = [(t, ms) for t, ms, alike in read if alike >= LIKE_ITSELF]
    if len(good) < max(LEAST_PASSES, len(read) // 2):
        return {'verdict': 'NOT_MEASURED', 'why': 'only %d of %d passes sound like the KO alone' % (len(good), len(read))}
    t, ms = np.array(good).T
    slope, level = np.polyfit(t, ms, 1)
    around = ms - np.median(ms)
    return {'verdict': 'MEASURED', 'passes': len(read), 'left_out': len(read) - len(good), 'seconds': round(float(t[-1] - t[0]), 1),
            'drift_ms': round(float(slope * (t[-1] - t[0])), 2), 'within_ms_95': round(float(np.quantile(np.abs(around), 0.95)), 2), 'furthest_ms': round(float(np.abs(around).max()), 2)}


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
