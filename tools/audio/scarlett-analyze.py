import json
import sys
import wave

import numpy as np

d = sys.argv[1]
meta = json.load(open(d + '/meta.json'))
w = wave.open(d + '/cap.wav', 'rb')
sr = w.getframerate()
x = np.frombuffer(w.readframes(w.getnframes()), np.int32).reshape(-1, w.getnchannels())[:, 0].astype(np.float64) / 2 ** 31
cap0 = meta['capStart']
events = [json.loads(line) for line in open(d + '/events.jsonl') if line.strip()]
clock = meta.get('captureClock') or [{'t': cap0, 'origin': cap0}]
clock_t = np.array([c['t'] for c in clock]) - cap0
clock_origin = np.array([c['origin'] for c in clock]) - cap0
LOST_BUFFER_MS = 2.0
lost_buffers = np.diff(clock_origin, prepend=clock_origin[0])
lost_buffers[np.abs(lost_buffers) <= LOST_BUFFER_MS] = 0.0
lost_before = np.cumsum(lost_buffers)
losses = [(clock_t[k - 1], clock_t[k]) for k in np.flatnonzero(lost_buffers)]
unbroken = clock_origin - lost_before
i, j = np.triu_indices(len(clock_t), 1)
clock_drift = float(np.median((unbroken[j] - unbroken[i]) / (clock_t[j] - clock_t[i]))) if len(clock_t) > 1 else 0.0
clock_offset = float(np.median(unbroken - clock_drift * clock_t))
capture_clock_spread = float(np.ptp(unbroken - clock_drift * clock_t))


def at(e):
    t = e['t'] - cap0
    slot = max(0, int(np.searchsorted(clock_t, t, side='right')) - 1)
    return (t * (1.0 - clock_drift) - clock_offset - lost_before[slot]) / 1000.0


def beside_a_loss(e):
    t = e['t'] - cap0
    return any(a - 1000.0 <= t <= b + 1000.0 for a, b in losses)


rms1ms = np.sqrt(np.convolve(x * x, np.ones(48) / 48, 'same'))
probes = [e for e in events if e.get('tag') == 'probe']
skipped = 0
by_phase = {}
for e in probes:
    c = at(e)
    a, b = int((c - 0.15) * sr), int((c + 0.5) * sr)
    if a < 0 or b > len(x):
        continue
    if beside_a_loss(e):
        skipped += 1
        continue
    floor = np.percentile(rms1ms[a:int((c - 0.02) * sr)], 99)
    seg = rms1ms[int((c - 0.02) * sr):b]
    peak = seg.max()
    if peak < 4.0 * floor:
        skipped += 1
        continue
    onset = np.argmax(seg > floor + 0.2 * (peak - floor))
    by_phase.setdefault(e.get('phase', 0), []).append((onset / sr - 0.02) * 1000.0)
phases = []
for p in sorted(by_phase):
    v = np.array(by_phase[p])
    med = float(np.median(v))
    phases.append({'phase': p, 'n': int(len(v)), 'median_ms': round(med, 2), 'mad_ms': round(float(np.median(np.abs(v - med))), 2)})
lat_med = phases[0]['median_ms'] / 1000.0 if phases else 0.0

steps = []
for e in events:
    if e.get('tag') != 'clearall':
        continue
    c = at(e) + lat_med
    a, b = int((c - 0.05) * sr), int((c + 0.12) * sr)
    if a < 1 or b > len(x):
        continue
    before = np.abs(np.diff(x[a:int(c * sr)])).max()
    around = np.abs(np.diff(x[int(c * sr) - 240:b])).max()
    level = np.sqrt(np.mean(x[a:int(c * sr)] ** 2))
    steps.append({'t': round(at(e), 2), 'loop_level_dbfs': round(float(20 * np.log10(level + 1e-12)), 1), 'max_step_before': round(float(before), 4), 'max_step_after_press': round(float(around), 4)})

rows = []
for line in open(d + '/tele.jsonl'):
    try:
        o = json.loads(line)
        rows.append((o['t'], json.loads(o['j'])))
    except ValueError:
        pass
tel = {}
if rows:
    def series(k):
        return [r[1].get(k) for r in rows if r[1].get(k) is not None]
    for k in ['alsa_roundtrip_samples', 'servo_roundtrip_samples', 'playback_gate_samples', 'latency_bias_samples', 'xruns', 'xruns_capture', 'xruns_playback']:
        v = series(k)
        if v:
            tel[k] = {'first': v[0], 'last': v[-1], 'min': min(v), 'max': max(v)}
    st = [r[1].get('stalls', {}) for r in rows]
    tel['stalls_last'] = st[-1] if st else {}
    xr = [(round((t - rows[0][0]) / 1000.0, 1), j.get('xruns')) for t, j in rows]
    tel['xrun_steps'] = [xr[i] for i in range(1, len(xr)) if xr[i][1] != xr[i - 1][1]][:40]

out = {
    'seconds': round(len(x) / sr, 1),
    'capture_clock_spread_ms': round(capture_clock_spread, 2),
    'capture_lost_audio': capture_clock_spread > 3.0 or bool(losses) or meta.get('overruns', 0) > 0,
    'capture_overruns': meta.get('overruns'),
    'timed_by': meta.get('timedBy', 'the arrival of the sound, which may be held back 10 ms and more'),
    'capture_lost_buffers_ms': [round(float(s), 2) for s in lost_buffers if s],
    'probe_latency_by_phase': phases,
    'probes_sent': len(probes),
    'probes_skipped_not_12db_over_floor': skipped,
    'latency_creep_ms': round(phases[-1]['median_ms'] - phases[0]['median_ms'], 2) if len(phases) > 1 else None,
    'clear_all_steps': steps,
    'telemetry': tel,
}
print(json.dumps(out, indent=1))
