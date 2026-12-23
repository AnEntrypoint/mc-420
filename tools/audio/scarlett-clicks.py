#!/usr/bin/env python3
import json
import sys
import wave

import numpy as np

HIGH_PASS_HZ = 6000.0
WINDOW_SECONDS = 0.6
LEAD_SECONDS = 0.05
CLICK_MARGIN_DB = 6.0
LOOPS_OVER_SILENCE_DB = 12.0
SILENCE_FROM_SECONDS = 0.3
PRESS_TAGS = ('erase', 'undo-erase', 'clear', 'undo-clear')
HOLD_SECONDS = {'erase': 1.0, 'undo-erase': 0.15, 'undo-clear': 0.15}

d = sys.argv[1]
meta = json.load(open(d + '/meta.json'))
w = wave.open(d + '/cap.wav', 'rb')
rate = w.getframerate()
x = np.frombuffer(w.readframes(w.getnframes()), np.int32).reshape(-1, w.getnchannels())[:, 0].astype(np.float64) / 2 ** 31
origin = np.median([c['origin'] for c in meta['captureClock']])
events = [json.loads(line) for line in open(d + '/events.jsonl') if line.strip()]

spectrum = np.fft.rfft(x)
f = np.fft.rfftfreq(len(x), 1.0 / rate)
spectrum *= 1.0 / (1.0 + (HIGH_PASS_HZ / np.maximum(f, 1.0)) ** 8)
high = np.abs(np.fft.irfft(spectrum, len(x)))


def db(v):
    return 20.0 * np.log10(max(float(v), 1e-9))


def second(e):
    return (e['t'] - origin) / 1000.0


def peak_from(t):
    a, b = int((t - LEAD_SECONDS) * rate), int((t + WINDOW_SECONDS) * rate)
    return db(high[max(a, 0):b].max()) if b < len(x) else None


presses = [(e['tag'], second(e) + HOLD_SECONDS.get(e['tag'], 0.0)) for e in events if e.get('tag') in PRESS_TAGS]
if not presses:
    sys.exit('no presses in this recording')
first = min(t for _, t in presses)
steady = next(second(e) for e in events if e.get('tag') == 'state' and e.get('at') == 'four loops') + 0.5
reference = [p for p in (peak_from(t) for t in np.arange(steady, first - 1.5, WINDOW_SECONDS / 2)) if p is not None]
loops_peak = max(reference)
span = x[int(steady * rate):int((first - 1.5) * rate)]
report = {'loops': {'windows': len(reference), 'high_peak_dbfs': round(loops_peak, 1), 'high_median_dbfs': round(float(np.median(reference)), 1),
                    'peak_dbfs': round(db(np.abs(span).max()), 1), 'rms_dbfs': round(db(np.sqrt(np.mean(span ** 2))), 1)}}
silent = x[int(SILENCE_FROM_SECONDS * rate):int((second(next(e for e in events if e.get('tag') == 'state' and e.get('at') == 'start')) - LEAD_SECONDS) * rate)]
silence_rms = db(np.sqrt(np.mean(silent ** 2))) if len(silent) else None
loops_over_silence = report['loops']['rms_dbfs'] - silence_rms if len(silent) else 0.0
report['silence_rms_dbfs'] = round(silence_rms, 1) if len(silent) else None
if loops_over_silence < LOOPS_OVER_SILENCE_DB:
    report['clicks'] = None
    print(json.dumps(report))
    print('NOT MEASURED: the loops are %.1f dB above the silence before them, a click test needs %.0f' % (loops_over_silence, LOOPS_OVER_SILENCE_DB))
    sys.exit(2)
clicks = 0
for tag in PRESS_TAGS:
    peaks = [p for p in (peak_from(t) for name, t in presses if name == tag) if p is not None]
    if not peaks:
        continue
    over = int(sum(p > loops_peak + CLICK_MARGIN_DB for p in peaks))
    clicks += over
    report[tag] = {'n': len(peaks), 'worst_high_peak_dbfs': round(max(peaks), 1), 'median_high_peak_dbfs': round(float(np.median(peaks)), 1), 'clicks': over}
report['clicks'] = clicks
print(json.dumps(report))
sys.exit(1 if clicks else 0)
