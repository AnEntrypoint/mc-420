import json
import sys

SOUND_AGAIN_WITHIN_S = 1.0
MOST_XRUNS = 4

d = sys.argv[1]
rows = [json.loads(line) for line in open(d + '/jam.jsonl') if line.endswith('}\n')]
polls = [r for r in rows if 'n' in r]
at = {r['did']: r['t'] for r in rows if 'did' in r}
faults = []


def last_before(t):
    return [r for r in polls if r['t'] <= t][-1]


pulled, back, end = last_before(at['pulled']), at['back'], polls[-1]
frozen = last_before(back)
sounding = next((r for r in polls if r['t'] > back and r['n'] > frozen['n']), None)
away = (sounding['t'] - back) / 1e9 if sounding else None
xruns = end['xr'] - pulled['xr']
if away is None:
    faults.append('the sound does not come back')
elif away > SOUND_AGAIN_WITHIN_S:
    faults.append('the sound needs %.1f s after the card is back' % away)
if xruns > MOST_XRUNS:
    faults.append('%d xruns for one pull' % xruns)
if end['play'] != pulled['play'] or end['ml'] != pulled['ml'] or not end['play']:
    faults.append('the loops are not as they were')
result = {'verdict': 'FAIL ' + '; '.join(faults) if faults else 'PASS', 'sound_again_s': away, 'xruns': xruns}
with open(d + '/jam-report.json', 'w') as f:
    json.dump(result, f)
print(json.dumps(result))
sys.exit(1 if faults else 0)
