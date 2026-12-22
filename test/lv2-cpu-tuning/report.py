import csv
import glob
import os
import re
import sys

results_dir, workflow = sys.argv[1], sys.argv[2]
with open(workflow) as f:
    shipped_lines = [line for line in f if 'g++ -shared' in line and '-march=x86-64' not in line]
shipped = 'generic'
if shipped_lines and all('-mcpu=cortex-a53' in line for line in shipped_lines):
    shipped = 'mcpu'
elif shipped_lines and all('-mtune=cortex-a53' in line for line in shipped_lines):
    shipped = 'mtune'

rows = []
for path in sorted(glob.glob(os.path.join(results_dir, '*', 'results.tsv'))):
    with open(path) as f:
        rows.extend(csv.DictReader(f, delimiter='\t'))

generic = {(r['bundle'], r['config']): r for r in rows if r['variant'] == 'generic'}
lines = ['| bundle | variant | config | instructions/block | vs generic | output vs generic |', '| --- | --- | --- | ---: | ---: | --- |']
failures = []
for r in rows:
    g = generic.get((r['bundle'], r['config']))
    versus, output = '', ''
    if g:
        versus = '%+.2f %%' % (100.0 * (float(r['instructions_per_block']) - float(g['instructions_per_block'])) / float(g['instructions_per_block']))
        output = 'bit-exact' if r['hash'] == g['hash'] else 'differs'
        if r['variant'] == shipped and r['hash'] != g['hash']:
            failures.append('%s %s %s differs from the generic build' % (r['bundle'], r['variant'], r['config']))
    lines.append('| %s | %s | %s | %.0f | %s | %s |' % (r['bundle'], r['variant'], r['config'], float(r['instructions_per_block']), versus, output))
text = '\n'.join(lines) + '\n\nbuild-lv2.yml ships the %s aarch64 build\n' % shipped
print(text)
summary = os.environ.get('GITHUB_STEP_SUMMARY')
if summary:
    with open(summary, 'a') as f:
        f.write('## LV2 aarch64 CPU tuning, callgrind instructions per 64-frame block\n\n' + text)
for failure in failures:
    print('shipped flag changes output: ' + failure)
sys.exit(1 if failures or not rows else 0)
