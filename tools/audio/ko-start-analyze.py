#!/usr/bin/env python3
import json
import sys
import wave

import numpy as np

RATE = 48000
HOP = 24
LOOP_BEATS = 8
SETTLED_WITHIN_MS = 3.0
LIKE_ITSELF = 0.9
REACH_MS = 75
RECORDER_STEADY_MS = {'the counter of the sound card': 3.0}
ARRIVAL_STEADY_MS = 30.0
BEFORE_THE_BEAT_S = 0.012
HIT_S = 0.102


def envelope(x):
    spectrum = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1.0 / RATE)
    spectrum[(f > 1000.0) | (f < 30.0)] = 0.0
    low = np.abs(np.fft.irfft(spectrum, len(x)))
    n = len(low) // HOP
    return np.sqrt((low[:n * HOP].reshape(n, HOP) ** 2).mean(axis=1))


def onsets(env):
    ahead = 6
    smooth = np.convolve(env, np.ones(4) / 4, 'same')
    rise = np.maximum(0.0, smooth[ahead:] - smooth[:-ahead])
    limit = 0.25 * np.quantile(rise, 0.999) if len(rise) else 0.0
    found = []
    i = 0
    while i < len(rise):
        if rise[i] > limit and limit > 0.0:
            j = i + int(np.argmax(rise[i:i + 60]))
            found.append(((j + ahead / 2) * HOP / RATE, float(rise[j])))
            i = j + 160
        else:
            i += 1
    return found


def read(folder):
    with wave.open(folder + '/cap.wav') as w:
        channels, width = w.getnchannels(), w.getsampwidth()
        raw = w.readframes(w.getnframes())
    kind = {2: np.int16, 4: np.int32}[width]
    return np.frombuffer(raw, kind).reshape(-1, channels)[:, 0].astype(np.float64) / float(np.iinfo(kind).max)


def low_part(x):
    spectrum = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1.0 / RATE)
    spectrum[(f > 1200.0) | (f < 30.0)] = 0.0
    return np.fft.irfft(spectrum, len(x))


def against_one_loop_later(low, at, loop):
    a = int((at - BEFORE_THE_BEAT_S) * RATE)
    size = int(HIT_S * RATE)
    later = low[a + int(loop * RATE):][:size]
    reach = REACH_MS * RATE // 1000
    if a < reach or len(later) < size:
        return None
    around = low[a - reach:a + size + reach]
    power = np.sqrt(np.convolve(around ** 2, np.ones(size), 'valid') * (later ** 2).sum()) + 1e-9
    alike = np.correlate(around, later, 'valid') / power
    best = int(np.argmax(alike))
    return 1000.0 * (best - reach) / RATE, float(alike[best])


def lost_audio(meta, since_ms):
    clock = meta.get('captureClock') or []
    origins = [c['origin'] for c in clock if c['t'] >= since_ms]
    if meta.get('originAtTheEnd') is not None:
        origins.append(meta['originAtTheEnd'])
    same_samples_as_the_mc420 = 'aloop_looper' in meta.get('source', '')
    apart = [b - a for a, b in zip(origins, origins[1:])] if same_samples_as_the_mc420 else [max(origins) - min(origins)] if origins else []
    return meta.get('overruns', 0) > 0 or any(abs(d) > RECORDER_STEADY_MS.get(meta.get('timedBy'), ARRIVAL_STEADY_MS) for d in apart)


def judge(x, low, cap_start_ms, finish, played):
    s = played['s']
    if not s or not s['length'] or s['length'] < 1000:
        return {'verdict': 'NOT_MEASURED', 'why': 'no loop'}
    loop = s['length'] / RATE
    beat = loop / LOOP_BEATS
    press = (finish['t'] - cap_start_ms) / 1000.0
    settled = [t for t, _ in onsets(envelope(x[int((press + loop) * RATE):int((press + 3.0 * loop) * RATE)]))]
    if len(settled) < LOOP_BEATS:
        return {'verdict': 'NOT_MEASURED', 'why': 'the KO is not heard'}
    kick = np.angle(np.exp(2j * np.pi * np.array(settled) / beat).mean()) / (2 * np.pi) * beat
    rows = []
    for k in range(LOOP_BEATS + 1):
        found = against_one_loop_later(low, press + kick + k * beat, loop)
        if found:
            rows.append({'beat': k, 'late_ms': round(found[0], 1), 'like_itself': round(found[1], 2)})
    known = [r for r in rows if r['like_itself'] >= LIKE_ITSELF]
    on_grid = next((r['beat'] for i, r in enumerate(known) if all(abs(q['late_ms']) <= SETTLED_WITHIN_MS for q in known[i:])), None)
    return {'verdict': 'MEASURED', 'bpm': round(60.0 / beat, 2), 'on_the_grid_from_beat': on_grid, 'beats': rows,
            'start_late_us': (s.get('clock') or {}).get('start_late_us')}


def main():
    folder = sys.argv[1]
    events = [json.loads(line) for line in open(folder + '/events.jsonl')]
    meta = json.load(open(folder + '/meta.json'))
    cap_start = meta['capStart']
    x = read(folder)
    low = low_part(x)
    key = lambda e: (e.get('way'), e['round'])
    for finish in (e for e in events if e['tag'] == 'finish'):
        played = next((e for e in events if e['tag'] == 'played' and key(e) == key(finish)), None)
        if played and lost_audio(meta, finish['t']):
            print(json.dumps({'round': finish['round'], **({'way': finish['way']} if 'way' in finish else {}), 'verdict': 'NOT_MEASURED', 'why': 'the recorder lost audio'}))
        elif played:
            print(json.dumps({'round': finish['round'], **({'way': finish['way']} if 'way' in finish else {}), **judge(x, low, cap_start, finish, played)}))


main()
