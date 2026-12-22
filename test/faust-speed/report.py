import csv
import glob
import os
import subprocess
import sys

results_dir, variants_file, compare_tool = sys.argv[1], sys.argv[2], sys.argv[3]
must_match = [v for v in os.environ.get('MUST_MATCH', '').split(',') if v]
tolerance = os.environ.get('MAX_PEAK_DBFS')
tolerance = float(tolerance) if tolerance else None

variants = {}
with open(variants_file) as f:
    for row in csv.DictReader(f, delimiter='\t'):
        variants[row['variant']] = row

rows = {}
for path in glob.glob(os.path.join(results_dir, '*', 'results.tsv')):
    with open(path) as f:
        for row in csv.DictReader(f, delimiter='\t'):
            rows[(row['variant'], row['frames'], row['scenario'], row['stage'])] = row


def dump_of(variant, scenario, frames):
    return os.path.join(results_dir, variant, '%s-%s.raw' % (scenario, frames))


def difference(variant, scenario, frames, pre_channels, post_channels):
    peaks = []
    out = subprocess.run([compare_tool, dump_of('base', scenario, frames), dump_of(variant, scenario, frames), frames, pre_channels, post_channels],
                         capture_output=True, text=True).stdout.split('\n')
    figures = {}
    for line in out:
        parts = line.split()
        if len(parts) >= 9 and parts[0] in ('pre', 'post'):
            figures[parts[0]] = 'peak %s dBFS, rms %s dBFS' % (parts[6], parts[8])
            peaks.append(float(parts[6]))
    return figures, (max(peaks) if len(peaks) == 2 else None)


lines = []
lines.append('| variant | flags | rewrite | codegen s | frames | scenario | pre Ir/block | post Ir/block | total | vs base | D1 miss/block | output vs base |')
lines.append('| --- | --- | --- | ---: | ---: | --- | ---: | ---: | ---: | ---: | ---: | --- |')
failures = []
for variant in variants:
    meta = variants[variant]
    for frames in ('64', '128'):
        for scenario in ('idle', 'sound', 'voices', 'controls'):
            pre = rows.get((variant, frames, scenario, 'pre'))
            post = rows.get((variant, frames, scenario, 'post'))
            base_pre = rows.get(('base', frames, scenario, 'pre'))
            base_post = rows.get(('base', frames, scenario, 'post'))
            if not pre or not post:
                lines.append('| %s | %s | %s | %s | %s | %s | missing | | | | | |' % (variant, meta['flags'], meta['rewrite'], meta['codegen_seconds'], frames, scenario))
                if variant in must_match:
                    failures.append('%s %s %s: no result' % (variant, frames, scenario))
                continue
            total = float(pre['instructions_per_block']) + float(post['instructions_per_block'])
            misses = float(pre['d1_misses_per_block']) + float(post['d1_misses_per_block'])
            versus = ''
            output = ''
            if base_pre and base_post:
                base_total = float(base_pre['instructions_per_block']) + float(base_post['instructions_per_block'])
                versus = '%+.2f %%' % (100.0 * (total - base_total) / base_total)
                same = pre['hash'] == base_pre['hash'] and post['hash'] == base_post['hash']
                if same:
                    output = 'bit-exact'
                else:
                    figures, peak = difference(variant, scenario, frames, pre['channels'], post['channels'])
                    output = 'differs: pre %s; post %s' % (figures.get('pre', '?'), figures.get('post', '?'))
                    within = tolerance is not None and peak is not None and peak <= tolerance
                    if variant in must_match and not within:
                        failures.append('%s %s %s: %s' % (variant, frames, scenario, output))
            lines.append('| %s | %s | %s | %s | %s | %s | %.0f | %.0f | %.0f | %s | %.0f | %s |' % (
                variant, meta['flags'], meta['rewrite'], meta['codegen_seconds'], frames, scenario,
                float(pre['instructions_per_block']), float(post['instructions_per_block']), total, versus, misses, output))

text = '\n'.join(lines) + '\n'
print(text)
summary = os.environ.get('GITHUB_STEP_SUMMARY')
if summary:
    with open(summary, 'a') as f:
        f.write('## Faust stage cost per block (callgrind on aarch64, musl)\n\n' + text)
        if failures:
            f.write('\n**Must match base but differ:**\n\n' + '\n'.join('- ' + x for x in failures) + '\n')
for failure in failures:
    print('must match base: ' + failure)
sys.exit(1 if failures else 0)
