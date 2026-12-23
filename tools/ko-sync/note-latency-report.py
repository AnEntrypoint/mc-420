import json
import sys
import wave

import numpy as np

RATE = 48000
QUIET_BEFORE = 0.02
LISTEN = 0.2
LEAST_OVER_FLOOR = 8.0

d = sys.argv[1]
rows = [json.loads(line) for line in open(d + '/jam.jsonl') if line.endswith('}\n')]
notes = [r['t'] for r in rows if r.get('did') == 'note']
polls = [r for r in rows if 'n' in r]
began = next(int(line.split()[1]) for line in open(d + '/bytes.log') if line.startswith('W '))
with wave.open(d + '/out.wav') as w:
    x = np.frombuffer(w.readframes(w.getnframes()), np.int32).reshape(-1, w.getnchannels())[:, 0].astype(np.float64) / 2 ** 31
level = np.abs(x)
delays = []
for t in notes:
    at = int((t - began) * 1e-9 * RATE)
    if at < RATE or at + int(LISTEN * RATE) > len(level):
        continue
    floor = level[at - int(QUIET_BEFORE * RATE):at].max() + 1e-6
    after = level[at:at + int(LISTEN * RATE)]
    peak = after.max()
    if peak > LEAST_OVER_FLOOR * floor:
        delays.append(1000.0 * float(np.argmax(after > floor + 0.2 * (peak - floor))) / RATE)
rt = float(np.median([p['rt'] for p in polls[len(polls) // 2:]]))
result = {'verdict': 'PASS' if len(delays) > len(notes) / 2 else 'FAIL the notes are not heard', 'notes': len(notes), 'heard': len(delays)}
if delays:
    result.update(note_to_output_ms={'least': round(min(delays), 2), 'median': round(float(np.median(delays)), 2), 'most': round(max(delays), 2)},
                  alsa_round_trip_ms=round(rt / 48.0, 2), beyond_the_round_trip_ms=round(float(np.median(delays)) - rt / 48.0, 2), xruns=polls[-1]['xr'] - polls[0]['xr'])
with open(d + '/jam-report.json', 'w') as f:
    json.dump(result, f)
print(json.dumps(result))
