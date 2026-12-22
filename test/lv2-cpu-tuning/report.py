import csv
import glob
import os
import sys

results_dir = sys.argv[1]
rows = []
for path in sorted(glob.glob(os.path.join(results_dir, '*', 'results.tsv'))):
    with open(path) as f:
        rows.extend(csv.DictReader(f, delimiter='\t'))

reference = {(r['bundle'], r['config']): r for r in rows if r['variant'] == 'current/generic'}
lines = ['| bundle | variant | faust flags | cpu flag | config | instructions/block | vs current generic | output vs current generic |',
         '| --- | --- | --- | --- | --- | ---: | ---: | --- |']
failures = []
for r in rows:
    g = reference.get((r['bundle'], r['config']))
    versus, output = '', 'no reference'
    if g:
        versus = '%+.2f %%' % (100.0 * (float(r['instructions_per_block']) - float(g['instructions_per_block'])) / float(g['instructions_per_block']))
        output = 'bit-exact' if r['hash'] == g['hash'] else 'differs'
    if r['variant'] == 'shipped' and output != 'bit-exact':
        failures.append('%s %s: the build-lv2.yml flags (%s, %s) give %s output' % (r['bundle'], r['config'], r['faust_flags'], r['cpu_flag'], output))
    lines.append('| %s | %s | %s | %s | %s | %.0f | %s | %s |' % (r['bundle'], r['variant'], r['faust_flags'], r['cpu_flag'], r['config'], float(r['instructions_per_block']), versus, output))
text = '\n'.join(lines) + '\n'
print(text)
summary = os.environ.get('GITHUB_STEP_SUMMARY')
if summary:
    with open(summary, 'a') as f:
        f.write('## LV2 aarch64 Faust flags and CPU tuning, callgrind instructions per 64-frame block\n\n' + text)
for failure in failures:
    print('shipped build changes output: ' + failure)
sys.exit(1 if failures or not rows else 0)
