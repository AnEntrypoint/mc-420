#!/usr/bin/env python3
import json
import sys

import numpy as np

d = sys.argv[1]
rows = [json.loads(x) for x in open(d + '/clicks.jsonl') if x.strip()]
clicks = [r for r in rows if 'frames' in r]
amp = np.median([r['amp'] for r in clicks]) if clicks else 0.0
heard = [r for r in clicks if r['amp'] > 0.5 * amp and r['amp'] > 0.02]
tele = [json.loads(x) for x in open(d + '/tele.jsonl') if x.strip()]
t0 = rows[0]['wall']
minute = lambda w: int((w - t0) // 60)
res = {'linked': rows[0]['linked'], 'clicks': len(clicks), 'heard': len(heard), 'resyncs': sum('resync' in r for r in rows)}
if heard:
    ms = sorted({minute(r['wall']) for r in heard})
    per = [[m, float(np.median([r['frames'] for r in heard if minute(r['wall']) == m]))] for m in ms]
    for row in per:
        t = [x for x in tele if minute(x['t'] / 1000.0) == row[0]]
        row += [round(float(np.mean([x[k] for x in t])), 1) if t else None for k in ('servo', 'alsa', 'gate')] + [t[-1]['xruns'] if t else None]
    v = np.array([p[1] for p in per])
    k = np.polyfit([p[0] for p in per], v, 1)[0] if len(per) > 1 else 0.0
    late = float(np.median(v[-5:]) - np.median(v[:5]))
    floor_rise = float(min(v[-15:]) - min(v[:5]))
    allv = np.array([r['frames'] for r in heard])
    res.update({
        'per_minute_columns': ['minute', 'click_frames', 'servo', 'alsa', 'gate', 'xruns'], 'per_minute': per,
        'click_ms': {'min': round(allv.min() / 48.0, 2), 'median': round(float(np.median(allv)) / 48.0, 2), 'max': round(allv.max() / 48.0, 2)},
        'mean_ms': round(float(v.mean()) / 48.0, 2), 'minutes_above_15_ms_pct': round(float(100 * np.mean(v > 720)), 1),
        'trend_over_run_ms': round(k * (per[-1][0] - per[0][0]) / 48.0, 3), 'slope_ms_per_hour': round(k * 60 / 48.0, 3), 'last5_minus_first5_ms': round(late / 48.0, 3), 'floor_rise_ms': round(floor_rise / 48.0, 3),
        'steps_over_half_block': [[per[i + 1][0], per[i][1], per[i + 1][1]] for i in range(len(per) - 1) if abs(per[i + 1][1] - per[i][1]) > 32],
    })
xruns = tele[-1]['xruns'] if tele else 0
res['xruns'] = xruns
valid = len(clicks) >= 600 and len(heard) >= 0.95 * len(clicks) and xruns < len(clicks) / 10
res['verdict'] = 'INVALID' if not valid else 'STAYS_UP' if res['floor_rise_ms'] > 64 / 48.0 else 'FLAT' if abs(res['last5_minus_first5_ms']) <= 64 / 48.0 else 'WANDERS' if abs(res['trend_over_run_ms']) <= 64 / 48.0 else 'GROWS' if res['trend_over_run_ms'] > 0 else 'SHRINKS'
print(json.dumps(res))
