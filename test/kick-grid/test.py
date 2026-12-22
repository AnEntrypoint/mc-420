import json
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np

RATE = 48000
TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools', 'ko-sync', 'kick-grid.py')
rng = np.random.default_rng(1)


def kick():
    t = np.arange(int(0.18 * RATE)) / RATE
    return 0.5 * np.sin(2 * np.pi * (50 * t + 4 * (1 - np.exp(-t * 30)))) * np.exp(-t * 18)


def snare():
    n = int(0.12 * RATE)
    return 0.3 * rng.standard_normal(n) * np.exp(-np.arange(n) / RATE * 30)


def hat():
    n = int(0.03 * RATE)
    noise = np.diff(rng.standard_normal(n + 1))
    return 0.1 * noise * np.exp(-np.arange(n) / RATE * 120)


def blip():
    t = np.arange(int(0.06 * RATE)) / RATE
    return 0.2 * np.sin(2 * np.pi * 1000 * t) * np.exp(-t * 60)


def add(x, sound, at):
    i = int(np.floor(at * RATE))
    part = at * RATE - i
    s = np.interp(np.arange(len(sound) + 1) - part, np.arange(len(sound)), sound, left=0, right=0)
    if 0 <= i and i + len(s) < len(x):
        x[i:i + len(s)] += s


def jam(tempos, beats, offset_ms=12.3, jitter_ms=0.3, drift_ms_per_hour=0.0, drop=(), slip_at=None, settle=0):
    x = 0.0005 * rng.standard_normal(int((sum(beats[i] * 60 / tempos[i] for i in range(len(tempos))) + 4) * RATE))
    t0 = 1.0
    for bpm, n in zip(tempos, beats):
        beat = 60.0 / bpm
        for k in range(n):
            at = t0 + k * beat
            add(x, blip(), at)
            if k in drop:
                continue
            ko = at + (offset_ms + rng.normal(0, jitter_ms) + drift_ms_per_hour * at / 3600) / 1000
            if k < settle:
                ko += (settle - k) * 0.03
            add(x, kick(), ko)
            add(x, hat(), ko + beat / 2)
            if (k + (1 if slip_at is not None and k >= slip_at else 0)) % 2 == 1:
                add(x, snare(), ko)
        t0 += n * beat + 0.5
    return x


def run(x):
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, 'jam.wav')
        w = wave.open(path, 'wb')
        w.setnchannels(1)
        w.setsampwidth(4)
        w.setframerate(RATE)
        w.writeframes((np.clip(x, -1, 1) * 2147483647).astype(np.int32).tobytes())
        w.close()
        r = subprocess.run([sys.executable, TOOL, path], capture_output=True, text=True)
        assert r.stdout, r.stderr
        return json.loads(r.stdout)


failed = 0


def expect(ok, what, seen):
    global failed
    failed += not ok
    print(('PASS ' if ok else 'FAIL ') + what + ('' if ok else ': ' + json.dumps(seen)))


r = run(jam([124.0], [240]))
s = r['segments'][0]
expect(r['verdict'] == 'PASS' and abs(s['offset_ms'] - 12.3) < 1.5 and s['spread_worst_ms'] < 2.0 and s['kicks'] == 240 and s['snare_heard'], 'a steady KO passes and its offset is found', r)
print('steady: offset %.2f ms for 12.30, worst spread %.2f ms' % (s['offset_ms'], s['spread_worst_ms']))
a = run(jam([124.0], [240], offset_ms=20.3))['segments'][0]
expect(abs(a['offset_ms'] - s['offset_ms'] - 8.0) < 0.2, '8 ms more offset reads as 8 ms more', a)
r = run(jam([124.0, 97.0, 150.0], [80, 80, 80], settle=3))
expect(len(r['segments']) == 3 and r['verdict'] == 'PASS' and all(1 <= q['beats_until_in_place'] <= 4 for q in r['segments']), 'three tempos are judged apart, with the beats each needs to settle', r)
r = run(jam([120.0], [240], drift_ms_per_hour=100.0))
expect(abs(r['segments'][0]['slope_ms_per_hour'] - 100.0) < 25.0, 'a slow drift is measured', r)
r = run(jam([120.0], [120], drop=(50, 51)))
expect(r['verdict'] == 'FAIL' and r['segments'][0]['missing_after_settling'] == 2, 'two missing kicks fail', r)
r = run(jam([120.0], [120], slip_at=60))
expect(r['verdict'] == 'FAIL' and r['segments'][0]['one_beat_slips'] == 1, 'a slip of one beat fails, by the snare', r)
silent = run(0.0005 * rng.standard_normal(RATE * 20))
expect(silent['verdict'] == 'NOT_MEASURED', 'silence is not a pass', silent)
print('kick-grid: ' + ('FAIL' if failed else 'PASS'))
sys.exit(1 if failed else 0)
