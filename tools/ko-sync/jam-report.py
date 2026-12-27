import bisect
import json
import os
import sys
from statistics import median

import numpy as np

d = sys.argv[1]
rows = [json.loads(l) for l in open(d + '/jam.jsonl') if l.endswith('}\n')]
polls = [r for r in rows if 'n' in r]
acts = [r for r in rows if 'did' in r]
t0 = polls[0]['t']
minute = lambda t: (t - t0) / 6e10
PUNCH_SPEEDS = (0.5, 2.0)
PUNCH_POLLS = 5
wrap = lambda x, m: (x + m / 2) % m - m / 2

def steady_punch_takes(polls):
    takes, spans, runs = [], [], {}
    for a, b in zip(polls, polls[1:]):
        step = b['n'] - a['n']
        for i in range(20):
            w = b['wl'][i]
            same_take = a['wl'][i] == w and a['wi'][i] == b['wi'][i] and a['ml'] == b['ml'] > 0 and b['rb'] >= 1
            ran = (b['rp'][i] - a['rp'][i]) % w if w > 1 else 0
            steady = same_take and a['sp'] == b['sp'] == 1.0 and not (a['rec'] | b['rec']) >> i & 1 and 0 < 2.2 * step < w and any(abs(ran - v * step) < 0.03 * step for v in PUNCH_SPEEDS)
            if not steady:
                runs.pop(i, None)
                continue
            run = runs.setdefault(i, {'n': 0, 'since': a['t']})
            run['n'] += 1
            if run['n'] < PUNCH_POLLS:
                continue
            if run['n'] == PUNCH_POLLS:
                spans.append([i, run['since'], b['t']])
                takes.append({'minute': round(minute(run['since']), 2), 'looper': i, 'speed': round(ran / step, 1), 'loop_beats': round(w * b['rb'] / b['ml'], 2)})
                run['span'] = spans[-1]
            run['span'][2] = b['t']
    return takes, spans

def punches_around_stop(polls, acts):
    checked = []
    for act in acts:
        if act['did'] != 'punch_around_stop':
            continue
        i, speeds = act['slot'], []
        after = [r for r in polls if act['t'] <= r['t'] <= act['t'] + 1.3e9]
        for a, b in zip(after, after[1:]):
            w, step = b['wl'][i], b['n'] - a['n']
            if a['wl'][i] == w and w > 1 and a['sp'] == b['sp'] == 1.0 and a['ml'] == b['ml'] and 0 < 2.2 * step < w:
                speeds.append(((b['rp'][i] - a['rp'][i]) % w) / step)
        if len(speeds) >= 3:
            checked.append({'minute': round(minute(act['t']), 2), 'looper': i, 'held_at_stop': act['held_at_stop'], 'wanted': act['wanted'], 'plays_at': round(median(speeds), 2)})
    return checked

slips, seen, epoch, epochs = [], {}, 0, []
punched_takes, punched = steady_punch_takes(polls)
around_stop = punches_around_stop(polls, acts)
wrong_punch = [p for p in around_stop if abs(p['plays_at'] - p['wanted']) > 0.05]
calm = 0
prev = None
for r in polls:
    before, prev = prev, r
    if before is None or r['ml'] != before['ml']:
        epoch += 1
        seen = {}
        if r['ml'] > 0:
            epochs.append((r['t'], r['ml'], r['rb']))
    if r['ml'] <= 0 or r['rb'] < 1:
        continue
    if r['sp'] != 1.0:
        calm = r['t'] + 3e9
    beat = r['ml'] / r['rb']
    for i in range(20):
        w = r['wl'][i]
        frozen = before is not None and before['rp'][i] == r['rp'][i]
        if w <= 1 or frozen or r['sf'][i] >= 8 or r['rec'] >> i & 1:
            seen.pop(i, None)
            continue
        if r['t'] < calm:
            continue
        if any(since <= r['t'] <= until and i == looper for looper, since, until in punched):
            seen.pop(i, None)
            continue
        off = (r['rp'][i] - r['lb'][i] - r['n']) % w
        key = (w, r['wi'][i])
        s = seen.get(i)
        if s is None or s['key'] != key:
            seen[i] = {'key': key, 'off': off, 'pending': 0, 'since': r['t']}
            continue
        moved = wrap(off - s['off'], w)
        if abs(moved) > 0.2 * beat:
            s['pending'] += 1
            if s['pending'] == 3:
                slips.append({'minute': round(minute(r['t']), 2), 'looper': i, 'beats': round(moved / beat, 3), 'loop_beats': round(w / beat, 2), 'first_loop_beats': r['rb'], 'shuffle': r['sh']})
                s.update(off=off, pending=0)
        else:
            s['pending'] = 0

press_errors, since = [], 0
for before, r in zip(polls, polls[1:]):
    since = 0 if r['ml'] != before['ml'] else since + 1
    if since != 2 or r['ml'] <= 0 or r['rb'] < 1 or 'arm' not in r:
        continue
    press_errors.append((minute(r['t']), wrap(r['n'] - r['arm'] - r['mp'], r['ml']) / 48.0, r['sp'] == 1.0 and r['sh'] == 0))
press_errors = [(round(m, 2), round(e, 2)) for m, e, plain in press_errors if plain]

ev = [(k, int(t), int(v)) for k, t, v in (l.split() for l in open(d + '/bytes.log') if len(l.split()) == 3)]
ticks, starts, count, base, running = [], [], 0, 0, False
skip = 0
for k, t, v in ev:
    if k != 'k':
        continue
    if skip:
        skip -= 1
        continue
    if v == 0xF2:
        skip = 2
    elif v == 0xFA:
        running, count = True, -1
        starts.append(t)
    elif v == 0xFC:
        running = False
    elif v == 0xF8 and running:
        count += 1
        ticks.append((t, count, len(starts)))
tt = [t for t, _, _ in ticks]
ko, ref = [], None
for r in polls:
    if r['ml'] <= 0 or r['rb'] < 1:
        ref = None
        continue
    j = bisect.bisect_right(tt, r['t']) - 1
    if j < 1 or j + 1 >= len(tt):
        continue
    beat = r['ml'] / r['rb']
    pos = (ticks[j][1] + min(1.5, (r['t'] - tt[j]) / max(1, tt[j] - tt[j - 1]))) / 24
    lead = pos - r['n'] / beat
    key = (r['ml'], ticks[j][2])
    if ref is None or ref[0] != key:
        ref = [key, r['t'], [], None]
    if r['t'] - ref[1] < 8e9:
        continue
    if r['t'] - ref[1] < 11e9:
        ref[2].append(lead)
        continue
    if ref[3] is None:
        if not ref[2]:
            continue
        ref[3] = median(ref[2])
        ko.append((r['t'], None, wrap(pos - r['mp'] / beat, r['rb'])))
    ko.append((r['t'], (lead - ref[3]) * beat / 48.0, None))
raw_moves = [(t, m) for t, m, _ in ko if m is not None]
moves = [(b[0], median((a[1], b[1], c[1]))) for a, b, c in zip(raw_moves, raw_moves[1:], raw_moves[2:]) if c[0] - a[0] < 1e9]
by_minute = {}
for t, m in moves:
    by_minute.setdefault(int(minute(t)), []).append(m)
ko_minute = {k: round(max(v, key=abs), 1) for k, v in by_minute.items()}

windows = [(t, v) for k, t, v in ev if k == 'w']
raw = np.fromfile(d + '/bytes.log.windows', dtype=np.float32) if windows else np.zeros(0, np.float32)
live, sampled, late_readings = [], [], []
LATE_READING_MS = 8.0
CHIRP_HALF_WIDTH = 60


def strongest_arrivals(m, count=3):
    m, out = m.copy(), []
    for _ in range(count):
        i = int(m.argmax())
        out.append([round(i / 48.0, 2), round(float(20 * np.log10(m[i] / (chirp @ chirp) + 1e-9)), 1)])
        m[max(0, i - CHIRP_HALF_WIDTH):i + CHIRP_HALF_WIDTH] = 0
    return out


c = np.arange(480) / 48000.0
chirp = np.sin(2 * np.pi * (1000.0 * c + 250000.0 * c * c))
for (t, kind), a in zip(windows, raw[:len(raw) // 9600 * 9600].reshape(-1, 9600)):
    m = np.abs(np.correlate(a[:4800] if kind == 1 else a, chirp, 'valid'))
    if m.max() > 6 * np.median(m):
        at_ms = float(m.argmax()) / 48.0
        (live if kind == 1 else sampled).append((minute(t), at_ms))
        if at_ms > LATE_READING_MS:
            late_readings.append({'minute': round(minute(t), 2), 'source': 'mic' if kind == 1 else 'sampler', 'arrivals_ms_db': strongest_arrivals(m)})


def tenths(v):
    v = [x for x in v if x[1] is not None]
    if not v:
        return None
    parts = {}
    for m, x in v:
        parts.setdefault(int(m // 5), []).append(x)
    parts = {k: p for k, p in parts.items() if len(p) >= 3} or parts
    return {'median_per_5_min': [round(median(p), 2) for _, p in sorted(parts.items())], 'max': round(max(x for _, x in v), 2), 'n': len(v)}


def growth(name, get):
    v = [(minute(r['t']), get(r)) for r in polls]
    parts = {}
    for m, x in v:
        parts.setdefault(int(m // 5), []).append(x)
    return [round(max(p), 1) for _, p in sorted(parts.items())]


POLL_LATENESS_NS = 5e8
first_loop_at = next((r['t'] for r in polls if r['ml'] > 0), float('inf'))
early_starts = sum(t < first_loop_at - POLL_LATENESS_NS for t in starts)
usual_servo = median(r['servo'] for r in polls)
first_gate = polls[0]['gate']


def share_of_time(over):
    spans = [(b['t'] - a['t'], over(a)) for a, b in zip(polls, polls[1:])]
    return round(100.0 * sum(d for d, high in spans if high) / max(1, sum(d for d, _ in spans)), 2)


def stall_recoveries():
    floor = min(r['gate'] for r in polls)
    out = []
    for at in (t for k, t, _ in ev if k == 'z'):
        before = next((r for r in reversed(polls) if r['t'] <= at), None)
        after = [r for r in polls if at < r['t'] <= at + 120e9]
        if before is None or not after or after[-1]['t'] < at + 20e9:
            continue
        usual = median(r['servo'] for r in polls if at - 10e9 <= r['t'] <= at)
        high = [r['t'] for r in after if r['gate'] > before['gate'] or r['servo'] > usual + 64]
        soon = next((r for r in after if r['t'] >= at + 2e9), after[-1])
        out.append({'minute': round(minute(at), 2), 'gate_before': before['gate'], 'gate_floor': floor, 'highest_gate_after': max(r['gate'] for r in after), 'highest_servo_rise_frames': round(max(r['servo'] for r in after) - usual, 1),
                    'seconds_until_back': round((high[-1] - at) * 1e-9, 1) if high else 0.0, 'xruns_within_2_s': soon['xr'] - before['xr']})
    return out


res = {
    'minutes': round(minute(polls[-1]['t']), 1), 'actions': len(acts), 'first_loops': len(epochs),
    'slips': len(slips), 'takes_ended_in_a_punch': punched_takes, 'first_slip': slips[0] if slips else None, 'slips_without_shuffle': sum(s['shuffle'] == 0 for s in slips), 'slip_examples': slips[:12],
    'punches_around_stop': len(around_stop), 'punch_not_as_at_stop': wrong_punch,
    'first_loops_measured': len(press_errors), 'first_loop_off_press_ms': [p for p in press_errors if abs(p[1]) > 1.5],
    'ko_worst_ms_per_minute': ko_minute, 'ko_align_beats': [round(a, 3) for _, m, a in ko if a is not None][:20],
    'ko_starts': len(starts), 'ko_starts_before_a_loop': early_starts,
    'live_latency_ms': tenths(live), 'sampler_note_ms': tenths(sampled), 'readings_over_8_ms': late_readings,
    'percent_of_time': {'gate_above_floor': share_of_time(lambda r: r['gate'] > first_gate), 'round_trip_over_15_ms': share_of_time(lambda r: r['rt'] > 720), 'servo_64_over_the_usual': share_of_time(lambda r: r['servo'] > usual_servo + 64)},
    'injected_stalls': stall_recoveries(),
    'growth_per_5_min': {n: growth(n, g) for n, g in {
        'gate_frames': lambda r: r['gate'], 'round_trip_frames': lambda r: r['rt'], 'servo_frames': lambda r: r['servo'], 'xruns': lambda r: r['xr'],
        'skipped_frames': lambda r: r['skip'], 'pool_chunks_used': lambda r: -r['free'], 'rss_kb': lambda r: r['rss'], 'midi_max_us': lambda r: r['midi_us'],
        'led_max_us': lambda r: r['led_us'], 'led_deferred': lambda r: r['led_def'], 'clock_max_late_us': lambda r: (r['clk'] or {}).get('max_late_us', 0),
        'loops': lambda r: sum(w > 1 for w in r['wl'])}.items()},
}
SHAPE = os.environ.get('KO_SHAPE') or 'duplex'
RATE_TOLERANCE = 0.01
NOMINAL_RATE = 48000.0
SILENT_DBFS = -40.0


def samples_per_second(polls):
    ts = [r['t'] * 1e-9 for r in polls]
    ns = [r['n'] for r in polls]
    mt, mn = sum(ts) / len(ts), sum(ns) / len(ns)
    spread = sum((t - mt) ** 2 for t in ts)
    return sum((t - mt) * (n - mn) for t, n in zip(ts, ns)) / spread if spread else 0.0


def playback_only_reading():
    settled = [r for r in polls if r['t'] - t0 > 2e9] or polls
    note_windows = [a for (t, kind), a in zip(windows, raw[:len(raw) // 9600 * 9600].reshape(-1, 9600)) if kind == 2]
    peaks = [round(float(20 * np.log10(np.abs(a).max() + 1e-12)), 1) for a in note_windows]
    kit = next((a for a in acts if a['did'] == 'kit_loaded'), None)
    rate = samples_per_second(settled)
    return {
        'shapes': sorted({str(r.get('shape')) for r in settled}), 'captures': sorted({str(r.get('cap')) for r in settled}),
        'playback_device': settled[-1].get('pb'), 'samples_per_second': round(rate, 1),
        'rate_off_percent': round(100.0 * (rate / NOMINAL_RATE - 1.0), 3), 'xruns': settled[-1]['xr'] - settled[0]['xr'],
        'kit': kit, 'note_windows': len(note_windows), 'notes_heard': len(sampled), 'note_peaks_dbfs': peaks,
    }


fails = []
if SHAPE == 'playback':
    playback = res['playback_only'] = playback_only_reading()
    if playback['shapes'] != ['playback'] or playback['captures'] != ['']:
        fails.append('shape_not_playback')
    if abs(playback['rate_off_percent']) > 100.0 * RATE_TOLERANCE:
        fails.append('rate_off')
    if not playback['note_windows'] or not any(p > SILENT_DBFS for p in playback['note_peaks_dbfs']) or 2 * playback['notes_heard'] < playback['note_windows']:
        fails.append('output_silent')
if wrong_punch:
    fails.append('punch_not_as_at_stop')
if slips:
    fails.append('loop_slip')
if res['first_loop_off_press_ms']:
    fails.append('first_loop_off_press')
if early_starts:
    fails.append('ko_started_without_a_loop')
if any(abs(v) > 5.0 for v in ko_minute.values()):
    fails.append('ko_displaced')
if live and res['live_latency_ms']['median_per_5_min'][-1] - res['live_latency_ms']['median_per_5_min'][0] > 1.4:
    fails.append('live_latency_growth')
measured = (res['playback_only']['note_windows'] >= 3) if SHAPE == 'playback' else len(live) >= 3
res['verdict'] = 'INVALID' if not measured or not moves else 'FAIL ' + ' '.join(fails) if fails else 'PASS'
json.dump(res, open(d + '/jam-report.json', 'w'))
print(json.dumps(res))
