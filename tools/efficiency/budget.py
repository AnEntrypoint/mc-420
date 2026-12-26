#!/usr/bin/env python3
import argparse
import concurrent.futures
import glob
import json
import os
import re
import shlex
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUDGET_FILE = 'tools/efficiency/budget.json'
TARGET_SOURCE = 'src/dsp/audio_thread.cpp'
DRUM_MACHINE_SOURCE = 'src/dsp/coded_drum_machine.c'
STAGE_BLOCKS = 750
CODED_KITS = (('sampler/coded', 13), ('sampler/coded-dearest', 15))
PASSED_KITS_SOURCE = 'src/dsp/coded_drums/passed.h'
STAGE_SCENARIOS = (('build', ('idle', 'sound', 'controls')), ('cloud', ('idle', 'sound', 'controls')), ('pre', ('idle', 'sound', 'voices', 'controls', 'turning')), ('space', ('idle', 'sound', 'controls')),
                   ('post', ('idle', 'sound', 'voices', 'controls')), ('swirl', ('idle', 'controls')), ('punch', ('idle', 'controls')),
                   ('cut', ('idle', 'controls')))
SAMPLER_BLOCKS = 1500
LOOPS_BLOCKS = (1000, 3000)
SURGE_STAGES = ['surge/engine-%02d' % engine for engine in range(16)] + ['surge/patched']
SURGE_ARGS = ('4', '64', '48000', '16', '0')
SURGE_DEADLINE_S = 600
WHERE_TOP = 12
SURGE_HARNESS = ('tools/surge-bench/', 'stepped-clock')
FIXED_ENV = {'PATH': '/usr/local/bin:/usr/bin:/bin', 'HOME': '/tmp', 'LC_ALL': 'C'}
FENCE = chr(96) * 3

VALUED = {'-o', '-c', '-MT', '-MF', '-MQ'}
BARE = {'-MD', '-MMD'}
PROFILE_ONLY = ('-fprofile-', '-fauto-profile', '-Wno-missing-profile', '-Wno-coverage-mismatch')


class BudgetError(Exception):
    pass


def compile_entry(database, source):
    for entry in json.load(open(database)):
        if entry['file'].endswith(source):
            return entry['arguments'] if 'arguments' in entry else shlex.split(entry['command'])
    raise BudgetError('no compile command for %s in %s' % (source, database))


def target_flags(words, source):
    kept, skipping = [], False
    for word in words[1:]:
        if skipping:
            skipping = False
        elif word in VALUED:
            skipping = True
        elif word not in BARE and not word.startswith(PROFILE_ONLY) and not word.endswith(source):
            kept.append(word)
    return kept


def run(command, **kw):
    done = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, **kw)
    if done.returncode != 0:
        raise BudgetError('%s failed (%d):\n%s%s' % (' '.join(command), done.returncode, done.stdout[-4000:], done.stderr[-4000:]))
    return done.stdout


def compile_database(out):
    cmake = os.path.join(out, 'cmake')
    absent_link = os.path.join(cmake, 'link-not-fetched')
    os.makedirs(absent_link, exist_ok=True)
    run(['cmake', '-S', 'src', '-B', cmake, '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
         '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', '-DFETCHCONTENT_SOURCE_DIR_ABLETONLINK=' + absent_link])
    return os.path.join(cmake, 'compile_commands.json')


def passed_shelf_kits():
    try:
        text = open(os.path.join(ROOT, PASSED_KITS_SOURCE)).read()
    except OSError:
        return 0
    found = re.search(r'SND_PASSED_KITS\s*=\s*(\d+)', text)
    return int(found.group(1)) if found else 0


def compiled_drum_machine(database, bin_dir):
    words = compile_entry(database, DRUM_MACHINE_SOURCE)
    built = os.path.join(bin_dir, 'coded_drum_machine.o')
    run([words[0]] + target_flags(words, DRUM_MACHINE_SOURCE) + ['-c', DRUM_MACHINE_SOURCE, '-o', built])
    return built


def build_harnesses(out):
    database = compile_database(out)
    words = compile_entry(database, TARGET_SOURCE)
    compiler, flags = words[0], target_flags(words, TARGET_SOURCE)
    with open(os.path.join(out, 'aloop-flags.txt'), 'w') as f:
        f.write(shlex.join([compiler] + flags) + '\n')
    bin_dir = os.path.join(out, 'bin')
    os.makedirs(bin_dir, exist_ok=True)
    harnesses = {
        'stages': ['-I', 'src/dsp', 'tools/efficiency/stages-bench.cpp'],
        'loops': ['tools/efficiency/loops-bench.cpp', 'src/dsp/loop_engine.cpp', 'src/dsp/sample_pool.cpp'],
        'sampler': ['-I', 'src', 'tools/efficiency/sampler-bench.cpp', 'src/dsp/sample_pool.cpp'],
        'sampler-coded': ['-DSAMPLER_BENCH_CODED', '-I', 'src', 'tools/efficiency/sampler-bench.cpp', 'src/dsp/sample_pool.cpp', 'src/dsp/coded_kits.cpp', compiled_drum_machine(database, bin_dir)],
    }
    commands = {name: [compiler] + flags + sources + ['-o', os.path.join(bin_dir, name)] for name, sources in harnesses.items()}
    commands['stepped-clock'] = ['gcc', '-O2', '-shared', '-fPIC', '-o', os.path.join(bin_dir, 'stepped-clock.so'), 'tools/efficiency/stepped-clock.c']
    with concurrent.futures.ThreadPoolExecutor(len(commands)) as pool:
        for done in [pool.submit(run, c) for c in commands.values()]:
            done.result()
    return bin_dir


def callgrind_totals(path):
    total = 0
    with open(path) as f:
        for line in f:
            if line.startswith(('summary:', 'totals:')):
                total = int(line.split()[1])
    return total


def callgrind_self_costs(path):
    names, costs = {}, {}
    fn, skip = '?', False

    def named(spec):
        m = re.match(r'\((\d+)\)\s*(.*)', spec)
        if not m:
            return spec
        if m.group(2):
            names[m.group(1)] = m.group(2)
        return names.get(m.group(1), spec)

    with open(path) as f:
        for line in f:
            if line.startswith('fn='):
                fn, skip = named(line[3:].strip()), False
            elif line.startswith('cfn='):
                named(line[4:].strip())
            elif line.startswith('calls='):
                skip = True
            elif line[:1].isdigit() or line[:1] in '+-*':
                if skip:
                    skip = False
                    continue
                parts = line.split()
                if len(parts) > 1:
                    costs[fn] = costs.get(fn, 0) + int(parts[1])
    return sorted(costs.items(), key=lambda kv: -kv[1])


def call_count(path, callee):
    pattern, current, count = re.compile(callee), '', 0
    with open(path) as f:
        for line in f:
            if line.startswith('cfn='):
                current = line[4:].strip()
            elif line.startswith('calls=') and pattern.search(current):
                count += int(line[6:].split()[0])
    return count


def self_cost_from(path, places):
    cost, place, inside, skip = 0, {'ob': '', 'fl': ''}, False, False
    with open(path) as f:
        for line in f:
            key = line[:3]
            if key in ('ob=', 'fl='):
                place[key[:2]] = line[3:].strip()
            elif key == 'fn=':
                inside = any(p in place['ob'] or p in place['fl'] for p in places)
                skip = False
            elif line.startswith('calls='):
                skip = True
            elif inside and (line[:1].isdigit() or line[:1] in '+-*'):
                if skip:
                    skip = False
                    continue
                parts = line.split()
                if len(parts) > 1:
                    cost += int(parts[1])
            elif skip and (line[:1].isdigit() or line[:1] in '+-*'):
                skip = False
    return cost


def file_name(stage):
    return stage.replace('/', '_')


def valgrind(out, stage, command, options=(), env=None):
    report = os.path.join(out, 'callgrind', file_name(stage) + '.out')
    done = subprocess.run(['valgrind', '--tool=callgrind', '--callgrind-out-file=' + report] + list(options) + command,
                          cwd=ROOT, capture_output=True, text=True, env=dict(FIXED_ENV, **(env or {})))
    if done.returncode != 0:
        raise BudgetError('%s: %s exited %d\n%s' % (stage, ' '.join(command), done.returncode, done.stderr[-4000:]))
    return report, ' '.join(done.stdout.split())


def write_where(out, stage, report, blocks):
    with open(os.path.join(out, 'where', file_name(stage) + '.tsv'), 'w') as f:
        for name, cost in callgrind_self_costs(report)[:WHERE_TOP]:
            f.write('%.1f\t%s\n' % (cost / blocks, name))


def collected(out, stage, blocks, command, env=None):
    report, fingerprint = valgrind(out, stage, command, ['--collect-atstart=no'], env)
    instructions = callgrind_totals(report)
    if instructions <= 0:
        raise BudgetError('%s: nothing was counted; the harness was built without <valgrind/callgrind.h>, so its client requests are missing' % stage)
    write_where(out, stage, report, blocks)
    return [(stage, instructions / blocks, blocks, fingerprint)]


def difference(out, stage, blocks, command_of, fingerprint_command=None):
    few, many = blocks
    report_few, _ = valgrind(out, stage + '/few', command_of(few))
    report_many, fingerprint = valgrind(out, stage, command_of(many))
    per_block = (callgrind_totals(report_many) - callgrind_totals(report_few)) / (many - few)
    write_where(out, stage, report_many, many)
    os.remove(report_few)
    if fingerprint_command:
        fingerprint = ' '.join(run(fingerprint_command).split())
    return [(stage, per_block, many - few, fingerprint)]


def surge_parts(base):
    parts = []
    for path in glob.glob(base + '.*'):
        suffix = path[len(base) + 1:]
        if suffix.isdigit():
            parts.append((int(suffix), path))
    return [path for _, path in sorted(parts)]


def surge_engines(out, bench, clock):
    base = os.path.join(out, 'callgrind', 'surge.out')
    command = ['valgrind', '--tool=callgrind', '--compress-strings=no', '--dump-before=*chooseEngine*',
               '--callgrind-out-file=' + base, bench] + list(SURGE_ARGS)
    with open(os.path.join(out, 'callgrind', 'surge.vg'), 'w') as log:
        process = subprocess.Popen(command, cwd=ROOT, stdout=log, stderr=log, env=dict(FIXED_ENV, LD_PRELOAD=clock))
        deadline = time.monotonic() + SURGE_DEADLINE_S
        while process.poll() is None and len(surge_parts(base)) <= len(SURGE_STAGES) + 1:
            if time.monotonic() > deadline:
                process.kill()
                raise BudgetError('surge: the engine segments did not finish within %d s' % SURGE_DEADLINE_S)
            time.sleep(1)
        if process.poll() is None:
            process.kill()
        process.wait()
    segments = []
    for path in surge_parts(base):
        renders = call_count(path, r'SurgeSynth::render\(')
        if renders == 0 and not segments:
            continue
        segments.append((path, renders, self_cost_from(path, SURGE_HARNESS)))
        if len(segments) == len(SURGE_STAGES):
            break
    if len(segments) < len(SURGE_STAGES):
        for path in surge_parts(base)[:4]:
            with open(path) as f:
                called = sorted({line.strip()[:120] for line in f if line.startswith(('cfn=', 'fn=')) and re.search(r'chooseEngine|SurgeSynth::(set|render|recall)|main', line)})
            print('budget: %s: %s' % (os.path.basename(path), '; '.join(called[:24])), file=sys.stderr)
        print(subprocess.run("readelf -sW %s | grep -E ' main$|chooseEngine|SurgeSynth6render|SurgeSynth12setPatch|SurgeSynth7setDial|main.cold' ; readelf -SW %s | head -60; readelf -lW %s | head -40" % (bench, bench, bench), shell=True, capture_output=True, text=True).stdout, file=sys.stderr)
        for path in surge_parts(base)[-1:]:
            costs, now = {}, ''
            with open(path) as f:
                called = False
                for line in f:
                    if line.startswith('fn='): now = line[3:].strip()
                    elif line.startswith('calls='): called = True
                    elif line[:1] in '0123456789+-*':
                        parts = line.split()
                        if not called and len(parts) > 1 and parts[-1].isdigit(): costs[now] = costs.get(now, 0) + int(parts[-1])
                        called = False
            for name, cost in sorted(costs.items(), key=lambda x: -x[1])[:30]: print('cost', cost, name[:140], file=sys.stderr)
        print('budget: %d dumps, the bench ended with %s' % (len(surge_parts(base)), process.returncode), file=sys.stderr)
        with open(os.path.join(out, 'callgrind', 'surge.vg')) as log:
            print(''.join(log.readlines()[-60:]), file=sys.stderr)
        raise BudgetError('surge: %d engine segments found, %d expected; chooseEngine in tools/surge-bench/bench.cpp must stay a called function' % (len(segments), len(SURGE_STAGES)))
    if len({renders for _, renders, _ in segments}) != 1:
        raise BudgetError('surge: engine segments render different block counts: %s' % [r for _, r, _ in segments])
    rows = []
    for stage, (path, renders, harness) in zip(SURGE_STAGES, segments):
        total = callgrind_totals(path)
        if not 0 < harness < total:
            raise BudgetError('%s: the bench harness costs %d of %d instructions; tools/surge-bench/bench.cpp has no debug file names' % (stage, harness, total))
        rows.append((stage, (total - harness) / renders, renders, 'bench harness %.1f %% of the segment left out' % (100.0 * harness / total)))
        write_where(out, stage, path, renders)
    return rows


def count_jobs(inputs, bin_dir):
    bench = os.path.join(inputs, 'surge', 'surge_bench')
    os.chmod(bench, 0o755)
    clock = os.path.join(bin_dir, 'stepped-clock.so')
    jobs = [('surge', lambda out: surge_engines(out, bench, clock))]
    for stage, scenarios in STAGE_SCENARIOS:
        for scenario in scenarios:
            name = '%s/%s' % (stage, scenario)
            command = [os.path.join(bin_dir, 'stages'), stage, scenario, str(STAGE_BLOCKS)]
            jobs.append((name, lambda out, s=name, c=command: collected(out, s, STAGE_BLOCKS, c)))
    sampler_scenes = [('sampler/' + scene, ['sampler', scene, str(SAMPLER_BLOCKS)]) for scene in ('drums', 'keys', 'grains')]
    if passed_shelf_kits() != 0:
        sampler_scenes += [(name, ['sampler-coded', 'coded', str(SAMPLER_BLOCKS), str(kit)]) for name, kit in CODED_KITS]
    for name, words in sampler_scenes:
        command = [os.path.join(bin_dir, words[0])] + words[1:]
        jobs.append((name, lambda out, s=name, c=command: collected(out, s, SAMPLER_BLOCKS, c)))
    loops = os.path.join(bin_dir, 'loops')
    for scene in ('steady', 'shuffle', 'busy', 'top', 'shaped', 'shaping', 'own', 'own-moving', 'everything'):
        name = 'loops/' + scene
        jobs.append((name, lambda out, s=name, sc=scene: difference(
            out, s, LOOPS_BLOCKS, lambda blocks: [loops, sc, str(blocks)], [loops, sc, str(LOOPS_BLOCKS[1]), 'hash'])))
    return jobs


def count(args):
    inputs, out = os.path.abspath(args.inputs), os.path.abspath(args.out)
    for sub in ('callgrind', 'where'):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    bin_dir = build_harnesses(out)
    rows, failures = [], []
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
        futures = [pool.submit(job, out) for _, job in count_jobs(inputs, bin_dir)]
        for done in concurrent.futures.as_completed(futures):
            try:
                rows += done.result()
            except BudgetError as e:
                failures.append(str(e))
    measured = os.path.join(out, 'measured.tsv')
    with open(measured, 'w') as f:
        f.write('stage\tinstructions_per_block\tblocks\toutput\n')
        for stage, per_block, blocks, fingerprint in sorted(rows):
            f.write('%s\t%.1f\t%d\t%s\n' % (stage, per_block, blocks, fingerprint))
    print(open(measured).read(), end='')
    for failure in failures:
        print('budget: ' + failure, file=sys.stderr)
    return 1 if failures else 0


def read_measured(path):
    measured = {}
    with open(path) as f:
        next(f)
        for line in f:
            stage, per_block, _, fingerprint = line.rstrip('\n').split('\t', 3)
            measured[stage] = (float(per_block), fingerprint)
    return measured


STATED = re.compile(r'^Budget:\s*(.+)$', re.M)
STATED_ENTRY = re.compile(r'(\S+)\s+([+-]?\d+(?:\.\d+)?)\s*%')


def stated_changes(messages):
    changes = []
    for line in STATED.findall(messages):
        changes += [(name, float(percent)) for name, percent in STATED_ENTRY.findall(line)]
    return changes


def covers(name, stage):
    return stage == name or stage.startswith(name.rstrip('/') + '/')


def git(*words):
    return subprocess.run(['git'] + list(words), cwd=ROOT, capture_output=True, text=True).stdout


def messages_since_budget_change():
    last = git('log', '-1', '--format=%H', '--', BUDGET_FILE).strip()
    if not last:
        return git('log', '-1', '--format=%B'), 'HEAD'
    return git('log', '--format=%B', last + '..HEAD'), last[:10] + '..HEAD'


def judged(planned, measured, changes, tolerance):
    rows, proposed = [], dict(planned)
    for stage in sorted(set(planned) | set(measured)):
        if stage not in measured:
            rows.append((stage, planned[stage], None, None, None, None, 'GONE: in budget.json but no longer measured'))
            proposed.pop(stage, None)
            continue
        value = measured[stage][0]
        if stage not in planned:
            rows.append((stage, None, None, value, None, value, 'NEW: add it to budget.json'))
            proposed[stage] = value
            continue
        allowed = planned[stage]
        for name, percent in changes:
            if covers(name, stage):
                allowed *= 1.0 + percent / 100.0
        growth = (value / allowed - 1.0) * 100.0
        if growth > tolerance:
            rows.append((stage, planned[stage], allowed, value, growth, None,
                         'OVER: state it as "Budget: %s %+.1f %%" or raise budget.json' % (stage, growth)))
            continue
        lower = growth < -tolerance
        if lower or allowed != planned[stage]:
            proposed[stage] = value
        rows.append((stage, planned[stage], allowed, value, growth, proposed[stage] if proposed[stage] != planned[stage] else None,
                     'ok, %.1f %% under what is allowed' % -growth if lower else 'ok'))
    return rows, proposed


def failing(verdict):
    return verdict.split(':')[0] in ('OVER', 'NEW', 'GONE')


def check(args):
    budget = json.load(open(args.budget)) if os.path.exists(args.budget) else {'block_frames': 64, 'tolerance_percent': 1, 'stages': {}}
    tolerance = float(budget.get('tolerance_percent', 1.0))
    measured = read_measured(args.measured)
    if args.messages:
        messages, since = open(args.messages).read(), args.messages
    else:
        messages, since = messages_since_budget_change()
    changes = stated_changes(messages)
    rows, proposed = judged(budget['stages'], measured, changes, tolerance)
    show = lambda v: '-' if v is None else '%.1f' % v
    lines = ['## Instruction budget, aarch64, per %d-frame block' % budget.get('block_frames', 64), '',
             'Tolerance %.1f %%. Stated changes from the commit messages since the last change to %s (%s): %s.' % (
                 tolerance, BUDGET_FILE, since, ', '.join('%s %+.1f %%' % c for c in changes) or 'none'), '',
             '| stage | budget.json | allowed | measured | vs allowed | proposed | verdict |',
             '| --- | ---: | ---: | ---: | ---: | ---: | --- |']
    for stage, planned_value, allowed, value, growth, proposal, verdict in rows:
        lines.append('| %s | %s | %s | %s | %s | %s | %s |' % (stage, show(planned_value), show(allowed), show(value),
                                                              '-' if growth is None else '%+.2f %%' % growth, show(proposal), verdict))
    where_dir = os.path.join(os.path.dirname(os.path.abspath(args.measured)), 'where')
    for stage, _, _, _, _, _, verdict in rows:
        path = os.path.join(where_dir, file_name(stage) + '.tsv')
        if failing(verdict) and os.path.exists(path):
            lines += ['', '### %s: self cost per block' % stage, '', FENCE, open(path).read().rstrip(), FENCE]
    failed = sum(1 for row in rows if failing(row[-1]))
    changed = sum(1 for row in rows if row[5] is not None)
    lines += ['', '%d of %d stages fail.' % (failed, len(rows)) if failed else 'Every stage is within its budget.']
    if changed:
        lines += ['', '%d stages have a proposed budget; budget-proposed.json in the budget artifact is tools/efficiency/budget.json with them.' % changed]
    summary = '\n'.join(lines) + '\n'
    with open(args.summary, 'w') as f:
        f.write(summary)
    budget['stages'] = {k: round(v, 1) for k, v in sorted(proposed.items())}
    with open(args.proposed, 'w') as f:
        f.write(json.dumps(budget, indent=2) + '\n')
    print(summary)
    return 1 if failed else 0


def compare(args):
    a, b = read_measured(args.first), read_measured(args.second)
    worst = 0.0
    for stage in sorted(set(a) | set(b)):
        if stage not in a or stage not in b:
            print('%s is only in one run' % stage)
            return 1
        ppm = abs(a[stage][0] - b[stage][0]) / max(a[stage][0], 1.0) * 1e6
        worst = max(worst, ppm)
        same = 'same output' if a[stage][1] == b[stage][1] else 'OUTPUT DIFFERS'
        print('%s\t%.1f\t%.1f\t%.2f ppm\t%s' % (stage, a[stage][0], b[stage][0], ppm, same))
    print('largest difference %.2f ppm' % worst)
    return 0 if worst <= args.ppm else 1


def main():
    parser = argparse.ArgumentParser(description='aarch64 instruction budget of the audio stages')
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('count', help='build each stage with the aloop target flags and count it under callgrind')
    p.add_argument('inputs', help='dir with surge/surge_bench')
    p.add_argument('out')
    p.set_defaults(handler=count)
    p = sub.add_parser('check', help='compare measured counts with budget.json and the stated Budget: lines')
    p.add_argument('measured')
    p.add_argument('summary')
    p.add_argument('proposed')
    p.add_argument('--budget', default=os.path.join(ROOT, BUDGET_FILE))
    p.add_argument('--messages', help='file of commit messages to read instead of git log since the last budget.json change')
    p.set_defaults(handler=check)
    p = sub.add_parser('compare', help='two measured.tsv files agree to a few ppm')
    p.add_argument('first')
    p.add_argument('second')
    p.add_argument('--ppm', type=float, default=5.0)
    p.set_defaults(handler=compare)
    args = parser.parse_args()
    try:
        sys.exit(args.handler(args))
    except BudgetError as e:
        sys.exit('budget: %s' % e)


if __name__ == '__main__':
    main()
