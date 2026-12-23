import json
import sys
import wave

import numpy as np

LONGEST_LOOP = 2879756
RATE = 48000
LIKE_THE_TAKE = 0.9
SEARCH = RATE // 2

d = sys.argv[1]
rows = [json.loads(line) for line in open(d + '/jam.jsonl') if line.endswith('}\n')]
polls = [r for r in rows if 'n' in r]
at = {r['did']: r['t'] for r in rows if 'did' in r}
faults = []


def need(ok, what):
    if not ok:
        faults.append(what)


def seen(event):
    return [r for r in polls if r['t'] <= at[event]][-1] if event in at else None


closed, twice, later, cleared, after = (seen(e) for e in ('closed_itself', 'played_twice', 'later_take', 'cleared', 'next_first_loop'))
need(closed and not closed['rec'] and closed['play'] & 1, 'the take did not close itself and play')
need(closed and abs(closed['wl'][0] - LONGEST_LOOP) <= 1 and abs(closed['ml'] - LONGEST_LOOP) <= 1, 'the loop is not the longest one: %s, %s' % (closed and closed['wl'][0], closed and closed['ml']))
need(twice and twice['play'] & 1 and twice['wl'][0] == closed['wl'][0], 'the loop does not go on playing')
need(later and later['wl'][1] > 1 and later['play'] & 2, 'a later take beside it does not play')
need(cleared and not cleared['play'], 'the clear leaves something playing')
need(after and after['play'] and 1 < after['ml'] < LONGEST_LOOP, 'the next first loop does not play')
need(polls[-1]['xr'] == polls[0]['xr'], 'xruns: %d' % (polls[-1]['xr'] - polls[0]['xr']))

likeness, level, between = None, None, None
with wave.open(d + '/out.wav') as w:
    channels, width = w.getnchannels(), w.getsampwidth()
    x = np.frombuffer(w.readframes(w.getnframes()), {2: np.int16, 4: np.int32}[width]).reshape(-1, channels)[:, 0].astype(np.float64)
if closed and closed['arm'] > 0:
    begin = int(closed['arm']) + RATE
    size = LONGEST_LOOP - 4 * RATE
    take = x[begin:begin + size]
    around = x[begin + LONGEST_LOOP - SEARCH:begin + LONGEST_LOOP + size + SEARCH]
    if len(around) == size + 2 * SEARCH and np.any(take):
        points = len(around)
        cross = np.fft.irfft(np.fft.rfft(around, points) * np.conj(np.fft.rfft(take, points)), points)[:2 * SEARCH]
        best = int(np.argmax(cross))
        turn = around[best:best + size]
        likeness = float(np.dot(turn, take) / (np.linalg.norm(turn) * np.linalg.norm(take) + 1e-9))
        spectrum = np.fft.rfft(turn)
        turns_per_sample = np.fft.rfftfreq(size)
        shifts = np.arange(-1.0, 1.001, 0.05)
        shifted = [float(np.dot(np.fft.irfft(spectrum * np.exp(2j * np.pi * turns_per_sample * s), size), take) / (np.linalg.norm(turn) * np.linalg.norm(take) + 1e-9)) for s in shifts]
        between = {'samples': round(float(shifts[int(np.argmax(shifted))]), 2), 'likeness': round(max(shifted), 4)}
        level = float(20 * np.log10((np.linalg.norm(turn) + 1e-9) / np.linalg.norm(take)))
        need(likeness >= LIKE_THE_TAKE, 'the second pass does not sound like the take: %.3f' % likeness)
        need(abs(level) < 1.0, 'the second pass is %.2f dB off the take' % level)
    else:
        need(False, 'the sound of the take is not in the recording')
result = {'verdict': 'FAIL ' + '; '.join(faults) if faults else 'PASS', 'loop_samples': closed and closed['wl'][0], 'beats': closed and closed['rb'], 'likeness_of_the_second_pass': likeness, 'best_between_samples': between, 'level_db': level, 'xruns': polls[-1]['xr'] - polls[0]['xr']}
with open(d + '/jam-report.json', 'w') as f:
    json.dump(result, f)
print(json.dumps(result))
sys.exit(1 if faults else 0)
