#!/usr/bin/env python3
import json
import math
import sys

d = sys.argv[1]
rows = [json.loads(l) for l in open(d + '/jam.jsonl') if l.endswith('}\n')]
polls = [r for r in rows if 'n' in r and r.get('pl')]
acts = [r for r in rows if 'did' in r]
t0 = polls[0]['t']
minute = lambda t: round((t - t0) / 6e10, 2)
BLOCK = 64
STEPS_PER_BEAT = 4
wrap = lambda x, m: (x + m / 2) % m - m / 2

ready = next((a for a in acts if a['did'] == 'pattern_ready'), None)
arps = []
for a in acts:
    if a['did'] == 'arp_down':
        arps.append([a['t'], None])
    elif a['did'] == 'arp_up':
        arps[-1][1] = a['t']
arps = [s for s in arps if s[1]]


def same_run(a, b):
    return a['ml'] == b['ml'] > 0 and a['rb'] == b['rb'] >= 1 and not a['pl']['stopped'] and not b['pl']['stopped'] and a['pl']['notes'] == b['pl']['notes']


settled_since, offs, worst, moments = 0, [], None, []
for a, b in zip(polls, polls[1:]):
    if not same_run(a, b):
        settled_since = b['t']
        continue
    if b['t'] - settled_since < 1e9:
        continue
    beat = b['ml'] / b['rb']
    span = min(b['rb'], 16)
    if 16 % span and span % 16:
        continue
    off = wrap(b['pl']['beat'] - (b['mp'] + BLOCK) / beat, span) * beat
    offs.append(abs(off))
    if worst is None or abs(off) > abs(worst[1]):
        worst = (minute(b['t']), round(off, 2))
    if abs(off) > 3.0:
        moments.append([minute(b['t']), round(off, 2), b['skip'] - a['skip'], b['sp']])

held = []
for down, up in arps:
    inside = [r for r in polls if down <= r['t'] <= up]
    if len(inside) < 20 or any(not same_run(a, b) or a['skip'] != b['skip'] for a, b in zip(inside, inside[1:])):
        continue
    beats = 0.0
    for a, b in zip(inside, inside[1:]):
        beats += wrap((b['mp'] - a['mp']) / (b['ml'] / b['rb']), b['rb'])
    first = inside[0]['mp'] / (inside[0]['ml'] / inside[0]['rb'])
    lead = BLOCK / (inside[0]['ml'] / inside[0]['rb'])
    steps = math.ceil((first + beats + lead) * STEPS_PER_BEAT - 1e-3) - math.ceil((first + lead) * STEPS_PER_BEAT - 1e-3)
    struck = inside[-1]['pl']['onsets'] - inside[0]['pl']['onsets']
    held.append({'minute': minute(down), 'beats': round(beats, 2), 'steps': steps, 'strikes_with_the_pattern': struck})

passes, at_wrap, wrong, silent_polls = 0, None, [], []
for i, (a, b) in enumerate(zip(polls, polls[1:])):
    in_free = a['pl']['mode'] == b['pl']['mode'] == 0
    if not same_run(a, b) or not in_free:
        at_wrap = None
        continue
    if a['pl']['beat'] > 15.0 and b['pl']['beat'] < 1.0:
        if at_wrap is not None:
            passes += 1
            got = b['pl']['onsets'] - at_wrap
            if got != b['pl']['notes']:
                wrong.append([minute(b['t']), got, b['pl']['notes'], b['skip'], round((b['t'] - wrapped_at) * 1e-9, 2)])
                if len(silent_polls) < 5:
                    silent_polls.append([[round((r['t'] - b['t']) * 1e-9, 2), r['pl']['beat'], r['pl']['onsets'], r['mp'], r['n'] - b['n'], r['ml'], r['rb'], r['sp'], r['skip'], r['play']] for r in polls[max(0, i - 12):i + 6]])
        at_wrap, wrapped_at = b['pl']['onsets'], b['t']

late = [(minute(b['t']), b['pl']['worst_late_samples'], b['skip'] - a['skip']) for a, b in zip(polls, polls[1:]) if b['pl']['worst_late_samples'] > a['pl']['worst_late_samples'] >= 0 and b['pl']['worst_late_samples'] > 1.0]
notes = ready['notes'] if ready else 0
res = {
    'minutes': minute(polls[-1]['t']), 'pattern_notes': notes, 'keys_struck': ready['struck'] if ready else 0, 'pattern_points': ready['points'] if ready else 0,
    'position_checks': len(offs), 'pattern_off_the_loops_samples': {'median': round(sorted(offs)[len(offs) // 2], 2) if offs else None, 'worst': worst, 'over_3': moments[:20]},
    'passes': passes, 'passes_with_other_note_counts': wrong[:20], 'polls_at_such_passes': silent_polls, 'arp_holds': held, 'onsets': polls[-1]['pl']['onsets'], 'dropped': polls[-1]['pl']['dropped'],
    'onset_later_than_a_sample': late[:20], 'tempos': len({r['ml'] / r['rb'] for r in polls if r['ml'] > 0 and r['rb'] >= 1}), 'skipped_frames': polls[-1]['skip'], 'xruns': polls[-1]['xr'],
}
fails = []
if not notes or notes != res['keys_struck']:
    fails.append('pattern_not_as_struck')
if not offs or passes < 1 or not held:
    fails.append('nothing_measured')
if moments:
    fails.append('pattern_off_the_loops')
if any(w[1] != w[2] for w in wrong):
    fails.append('pass_note_count')
if res['dropped']:
    fails.append('dropped')
res['verdict'] = 'FAIL ' + ' '.join(fails) if fails else 'PASS'
json.dump(res, open(d + '/play-report.json', 'w'))
print(json.dumps(res))
