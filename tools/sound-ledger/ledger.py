#!/usr/bin/env python3
import argparse
import hashlib
import json
import math
import os
import re
import struct
import sys

import numpy as np
from scipy.signal import butter, sosfilt

QUIET_PEAK_DBFS = -80.0
STATED_TOLERANCE_DB = 0.5
OCTAVE_CENTRES_HZ = [31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0]
GRID_FIELDS = ['t', 'n', 'mp', 'arm', 'ml', 'rb', 'wl', 'rp', 'wi', 'sf', 'lb', 'rec', 'play', 'sp', 'sh', 'bpm', 'pl', 'xr', 'skip']
ONSET_LEVEL = 0.02
ONSET_REARM_SECONDS = 0.05
ONSET_MATCH_SAMPLES = 4800
NUMBER = r'(-?(?:\d+(?:\.\d+)?|inf))'
SOUND_LINE = re.compile(r'^Sound:\s*(?P<what>.+?),\s*peak\s+' + NUMBER + r'\s*dBFS,\s*RMS\s+' + NUMBER + r'\s*dBFS\s*$', re.M | re.I)
CHUNK = 1 << 20


def wav_layout(path):
    with open(path, 'rb') as f:
        head = f.read(12)
        if len(head) < 12 or head[:4] != b'RIFF' or head[8:12] != b'WAVE':
            raise ValueError('%s is not a WAV file' % path)
        size = os.path.getsize(path)
        fmt = None
        while True:
            chunk = f.read(8)
            if len(chunk) < 8:
                raise ValueError('%s has no data chunk' % path)
            name, length = chunk[:4], struct.unpack('<I', chunk[4:])[0]
            if name == b'fmt ':
                body = f.read(length)
                tag, channels, rate = struct.unpack('<HHI', body[:8])
                bits = struct.unpack('<H', body[14:16])[0]
                if tag == 0xFFFE and len(body) >= 26:
                    tag = struct.unpack('<H', body[24:26])[0]
                fmt = {'format': tag, 'channels': channels, 'rate': rate, 'bits': bits}
                f.seek(length & 1, 1)
            elif name == b'data':
                if fmt is None:
                    raise ValueError('%s has data before fmt' % path)
                offset = f.tell()
                usable = min(length, size - offset)
                block = fmt['channels'] * fmt['bits'] // 8
                return dict(fmt, offset=offset, frames=usable // block)
            else:
                f.seek(length + (length & 1), 1)


def wav_frames(path, layout, start, count):
    kinds = {(1, 16): '<i2', (1, 32): '<i4', (3, 32): '<f4'}
    kind = kinds.get((layout['format'], layout['bits']))
    if kind is None:
        raise ValueError('%s: unsupported sample format %s' % (path, layout))
    width = layout['bits'] // 8
    x = np.memmap(path, dtype=kind, mode='r', offset=layout['offset'] + start * layout['channels'] * width,
                  shape=(count * layout['channels'],))
    x = x.reshape(-1, layout['channels']).astype(np.float64)
    if layout['format'] == 1:
        x /= float(1 << (layout['bits'] - 1))
    return x


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(CHUNK), b''):
            h.update(block)
    return h.hexdigest()


def dbfs(value):
    return 20.0 * math.log10(value) if value > 0.0 else -math.inf


def shown(value):
    return '-inf' if value == -math.inf else '%.1f' % value


def saved_files(render):
    root = os.path.join(render, 'usb')
    found = {}
    for top, dirs, names in os.walk(root):
        dirs.sort()
        for name in sorted(names):
            path = os.path.join(top, name)
            rel = os.path.relpath(path, root)
            entry = {'bytes': os.path.getsize(path), 'sha256': sha256(path)}
            if name.lower().endswith('.wav'):
                try:
                    layout = wav_layout(path)
                    entry['wav'] = {k: layout[k] for k in ('format', 'channels', 'rate', 'bits', 'frames')}
                except ValueError as e:
                    entry['wav_error'] = str(e)
            found[rel] = entry
    return found


def jam_rows(render):
    grid, moves = [], []
    path = os.path.join(render, 'jam.jsonl')
    if not os.path.exists(path):
        return grid, moves
    with open(path) as f:
        for line in f:
            try:
                row = json.loads(line)
            except ValueError:
                continue
            if 'did' in row:
                moves.append(row)
            elif 'n' in row:
                grid.append([row.get(k) for k in GRID_FIELDS])
    return grid, moves


def clock_bytes(render):
    found = []
    path = os.path.join(render, 'bytes.log')
    if not os.path.exists(path):
        return found
    with open(path) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3 and parts[0] == 'K':
                found.append([int(parts[1]), int(parts[2])])
    return found


def onsets(path, layout):
    found = []
    rearm = int(ONSET_REARM_SECONDS * layout['rate'])
    last = -rearm - 1
    for start in range(0, layout['frames'], CHUNK):
        x = wav_frames(path, layout, start, min(CHUNK, layout['frames'] - start))
        loud = np.flatnonzero(np.abs(x).max(axis=1) >= ONSET_LEVEL) + start
        if len(loud) == 0:
            continue
        before = np.concatenate([[last], loud[:-1]])
        found += [int(i) for i in loud[loud - before > rearm]]
        last = int(loud[-1])
    return found


def manifest(render):
    out = os.path.join(render, 'out.wav')
    result = {'output': None, 'saved': saved_files(render)}
    if os.path.exists(out):
        layout = wav_layout(out)
        result['output'] = {k: layout[k] for k in ('format', 'channels', 'rate', 'bits', 'frames')}
        result['output']['sha256'] = sha256(out)
        result['onsets'] = onsets(out, layout)
    result['grid'], result['moves'] = jam_rows(render)
    result['clock'] = clock_bytes(render)
    with open(os.path.join(render, 'render.json'), 'w') as f:
        json.dump(result, f, separators=(',', ':'))
    return result


def load_manifest(render):
    path = os.path.join(render, 'render.json')
    if not os.path.exists(path):
        return manifest(render)
    with open(path) as f:
        return json.load(f)


def band_filters(rate):
    nyquist = rate / 2.0
    filters = []
    for centre in OCTAVE_CENTRES_HZ:
        low, high = centre / math.sqrt(2.0), min(centre * math.sqrt(2.0), nyquist * 0.98)
        filters.append((centre, butter(4, [low, high], 'bandpass', fs=rate, output='sos')))
    return filters


def residual(base_path, head_path, base_layout, head_layout):
    frames = min(base_layout['frames'], head_layout['frames'])
    channels = min(base_layout['channels'], head_layout['channels'])
    rate = head_layout['rate']
    filters = band_filters(rate)
    peak = np.zeros(channels)
    energy = np.zeros(channels)
    bands = np.zeros((len(filters), channels))
    states = [np.zeros((sos.shape[0], 2, channels)) for _, sos in filters]
    for start in range(0, frames, CHUNK):
        count = min(CHUNK, frames - start)
        d = wav_frames(head_path, head_layout, start, count)[:, :channels] - wav_frames(base_path, base_layout, start, count)[:, :channels]
        peak = np.maximum(peak, np.abs(d).max(axis=0))
        energy += np.square(d).sum(axis=0)
        for k, (_, sos) in enumerate(filters):
            y, states[k] = sosfilt(sos, d, axis=0, zi=states[k])
            bands[k] += np.square(y).sum(axis=0)
    n = max(frames, 1)
    per_channel = []
    for c in range(channels):
        per_channel.append({'peak_dbfs': dbfs(peak[c]), 'rms_dbfs': dbfs(math.sqrt(energy[c] / n)),
                            'bands_dbfs': {'%g' % centre: dbfs(math.sqrt(bands[k][c] / n)) for k, (centre, _) in enumerate(filters)}})
    return {'frames': frames, 'peak_dbfs': dbfs(float(peak.max()) if channels else 0.0),
            'rms_dbfs': dbfs(math.sqrt(float(energy.sum()) / (n * max(channels, 1)))), 'channels': per_channel}


def ranges(numbers):
    found = []
    for n in numbers:
        if found and n == found[-1][1] + 1:
            found[-1][1] = n
        else:
            found.append([n, n])
    return ','.join('%d' % a if a == b else '%d-%d' % (a, b) for a, b in found)


def rows_and_fields(a, b, names):
    if not (isinstance(a, list) and isinstance(b, list)):
        return None, None
    if all(isinstance(x, str) for x in a + b):
        return ','.join(sorted(set(a) ^ set(b))), None
    both = min(len(a), len(b))
    rows = [i for i in range(both) if a[i] != b[i]] + list(range(both, max(len(a), len(b))))
    if not names:
        return ranges(rows), None
    fields = [name for k, name in enumerate(names) if any(a[i][k] != b[i][k] for i in rows if i < both)]
    return ranges(rows), ','.join(fields)


def first_difference(a, b, names=None):
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            if names and isinstance(x, list) and isinstance(y, list):
                fields = [names[k] for k in range(min(len(x), len(y))) if x[k] != y[k]]
                return 'row %d differs in %s: %s against %s' % (i, ','.join(fields), x, y)
            return 'entry %d: %s against %s' % (i, json.dumps(x)[:200], json.dumps(y)[:200])
    if len(a) != len(b):
        return '%d entries against %d' % (len(a), len(b))
    return ''


def compare_onsets(base, head):
    base, head = base or [], head or []
    shifts = []
    j = 0
    unmatched = 0
    for t in base:
        while j < len(head) and head[j] < t - ONSET_MATCH_SAMPLES:
            j += 1
        if j < len(head) and abs(head[j] - t) <= ONSET_MATCH_SAMPLES:
            shifts.append(head[j] - t)
            j += 1
        else:
            unmatched += 1
    moved = [s for s in shifts if s]
    return {'base': len(base), 'head': len(head), 'matched': len(shifts), 'unmatched': unmatched, 'moved': len(moved),
            'largest_shift_samples': max((abs(s) for s in moved), default=0), 'same': base == head}


def compare(base_dir, head_dir):
    base, head = load_manifest(base_dir), load_manifest(head_dir)
    exact = []

    def check(item, a, b, names=None):
        detail = first_difference(a, b, names) if isinstance(a, list) and isinstance(b, list) else ('' if a == b else '%s against %s' % (a, b))
        entry = {'item': item, 'same': a == b, 'detail': detail}
        if a != b:
            rows, fields = rows_and_fields(a, b, names)
            entry.update({k: v for k, v in (('rows', rows), ('fields', fields)) if v is not None})
        exact.append(entry)

    out = {'exact': exact, 'saved_audio': []}
    if base['output'] and head['output']:
        fmt = lambda m: {k: m['output'][k] for k in ('format', 'channels', 'rate', 'bits')}
        check('output sample format', fmt(base), fmt(head))
        check('output length in frames', base['output']['frames'], head['output']['frames'])
        out['output'] = residual(os.path.join(base_dir, 'out.wav'), os.path.join(head_dir, 'out.wav'), wav_layout(os.path.join(base_dir, 'out.wav')),
                                 wav_layout(os.path.join(head_dir, 'out.wav')))
        out['onsets'] = compare_onsets(base.get('onsets'), head.get('onsets'))
    else:
        check('output recorded', bool(base['output']), bool(head['output']))
    check('loop grid', base['grid'], head['grid'], GRID_FIELDS)
    check('moves played', base['moves'], head['moves'])
    check('MIDI clock bytes at sample times', base['clock'], head['clock'])
    check('saved file names', sorted(base['saved']), sorted(head['saved']))
    for rel in sorted(set(base['saved']) & set(head['saved'])):
        b, h = base['saved'][rel], head['saved'][rel]
        if 'wav' in b and 'wav' in h:
            shape = lambda w: {k: w[k] for k in ('format', 'channels', 'rate', 'bits', 'frames')}
            check('saved %s sample format and length' % rel, shape(b['wav']), shape(h['wav']))
            if b['sha256'] != h['sha256']:
                bp, hp = os.path.join(base_dir, 'usb', rel), os.path.join(head_dir, 'usb', rel)
                if os.path.exists(bp) and os.path.exists(hp):
                    r = residual(bp, hp, wav_layout(bp), wav_layout(hp))
                    out['saved_audio'].append({'path': rel, 'peak_dbfs': r['peak_dbfs'], 'rms_dbfs': r['rms_dbfs']})
                else:
                    check('saved %s present for comparison' % rel, True, False)
        else:
            check('saved %s bytes' % rel, b['sha256'], h['sha256'])
    peaks = [out['output']['peak_dbfs']] if 'output' in out else []
    peaks += [s['peak_dbfs'] for s in out['saved_audio']]
    out['peak_dbfs'] = max(peaks) if peaks else -math.inf
    out['rms_dbfs'] = out['output']['rms_dbfs'] if 'output' in out else -math.inf
    return out


def stated_lines(message):
    found = []
    for m in SOUND_LINE.finditer(message or ''):
        found.append({'what': m.group('what'), 'peak_dbfs': float(m.group(2)), 'rms_dbfs': float(m.group(3))})
    return found


def agrees(stated, measured):
    if stated == measured:
        return True
    if math.isinf(stated) or math.isinf(measured):
        return False
    return abs(stated - measured) <= STATED_TOLERANCE_DB


def intended_changes(path):
    if not path or not os.path.exists(path):
        return []
    with open(path) as f:
        entries = json.load(f)
    for e in entries:
        unknown = set(e) - {'item', 'rows', 'fields', 'reason'}
        if unknown or not e.get('item') or not str(e.get('reason', '')).strip():
            raise SystemExit('%s: an entry has item, reason and, where the run prints them, rows and fields: %s' % (path, json.dumps(e)))
    return entries


def new_intended_changes(base_path, head_path):
    known = intended_changes(base_path)
    return [e for e in intended_changes(head_path) if e not in known]


def judge_exact(exact, intended):
    for e in exact:
        named = [n for n in intended if n['item'] == e['item'] and n.get('rows') == e.get('rows') and n.get('fields') == e.get('fields')]
        if not e['same'] and named:
            e['intended'] = named[0]['reason']


def entry_to_add(e):
    return json.dumps({**{k: e[k] for k in ('item', 'rows', 'fields') if k in e}, 'reason': '<why this change is meant>'})


def verdict(result, message, intended):
    stated = stated_lines(message)
    judge_exact(result['exact'], intended)
    broken = [e for e in result['exact'] if not e['same'] and 'intended' not in e]
    loud = result['peak_dbfs'] > QUIET_PEAK_DBFS
    matching = [s for s in stated if agrees(s['peak_dbfs'], round(result['peak_dbfs'], 1)) and agrees(s['rms_dbfs'], round(result['rms_dbfs'], 1))]
    reasons = []
    if broken:
        reasons.append('%d exact item(s) differ and tools/sound-ledger/intended.json does not name them' % len(broken))
    if loud and not matching:
        if stated:
            reasons.append('the Sound line states peak %s dBFS, RMS %s dBFS; measured peak %s dBFS, RMS %s dBFS (tolerance %.1f dB)' % (
                shown(stated[0]['peak_dbfs']), shown(stated[0]['rms_dbfs']), shown(result['peak_dbfs']), shown(result['rms_dbfs']), STATED_TOLERANCE_DB))
        else:
            reasons.append('the residual peak %s dBFS is above %.0f dBFS and the commit message has no Sound line' % (shown(result['peak_dbfs']), QUIET_PEAK_DBFS))
    unmatched = [n for n in intended if not any(e.get('intended') == n['reason'] and e['item'] == n['item'] for e in result['exact'])]
    return {'pass': not reasons, 'reasons': reasons, 'loud': loud, 'stated': stated, 'unmatched': unmatched, 'to_name': [entry_to_add(e) for e in broken],
            'line': 'Sound: <what changed>, peak %s dBFS, RMS %s dBFS' % (shown(result['peak_dbfs']), shown(result['rms_dbfs']))}


def summary(result, title, decision=None):
    lines = ['### %s' % title, '']
    if 'output' in result:
        o = result['output']
        lines.append('Null residual over %d frames: peak **%s dBFS**, RMS **%s dBFS**' % (o['frames'], shown(o['peak_dbfs']), shown(o['rms_dbfs'])))
        lines.append('')
        header = '| channel | peak dBFS | RMS dBFS | ' + ' | '.join('%g Hz' % c for c in OCTAVE_CENTRES_HZ) + ' |'
        lines += [header, '|' + '---|' * (3 + len(OCTAVE_CENTRES_HZ))]
        for c, ch in enumerate(o['channels']):
            bands = ' | '.join(shown(ch['bands_dbfs']['%g' % centre]) for centre in OCTAVE_CENTRES_HZ)
            lines.append('| %d | %s | %s | %s |' % (c, shown(ch['peak_dbfs']), shown(ch['rms_dbfs']), bands))
        on = result['onsets']
        lines += ['', 'Onsets: %d against %d, %d matched, %d moved (largest %d samples), %d unmatched' % (
            on['base'], on['head'], on['matched'], on['moved'], on['largest_shift_samples'], on['unmatched'])]
    for s in result['saved_audio']:
        lines.append('Saved %s: peak %s dBFS, RMS %s dBFS' % (s['path'], shown(s['peak_dbfs']), shown(s['rms_dbfs'])))
    lines += ['', '| exact item | same | first difference |', '|---|---|---|']
    for e in result['exact']:
        same = 'yes' if e['same'] else '**no, intended**' if 'intended' in e else '**no**'
        lines.append('| %s | %s | %s |' % (e['item'], same, e['detail'].replace('|', '/')[:300]))
    for e in result['exact']:
        if 'intended' in e:
            where = ''.join(', %s %s' % (k, e[k]) for k in ('rows', 'fields') if k in e)
            lines += ['', 'Intended: %s%s: %s' % (e['item'], where, e['intended'])]
    if decision:
        lines += ['', '**%s**' % ('pass' if decision['pass'] else 'fail')]
        lines += ['- %s' % r for r in decision['reasons']]
        for n in decision['unmatched']:
            lines.append('- named in intended.json, but no difference has exactly these rows and fields: %s' % json.dumps(n))
        if decision['to_name']:
            lines += ['', 'If this change is meant, a commit adds to tools/sound-ledger/intended.json, with its reason:', '']
            lines += ['    ' + e for e in decision['to_name']]
        if decision['loud']:
            lines += ['', 'A commit that means this change states it in its message:', '', '    ' + decision['line']]
    return '\n'.join(lines) + '\n'


def same_render(a, b):
    ma, mb = load_manifest(a), load_manifest(b)
    differences = ['%s has no out.wav' % r for r, m in ((a, ma), (b, mb)) if not m['output']]
    for key in ('output', 'grid', 'moves', 'clock', 'saved', 'onsets'):
        if ma.get(key) != mb.get(key):
            differences.append('%s: %s' % (key, first_difference(ma[key], mb[key]) if isinstance(ma.get(key), list) else 'differs'))
    return differences


def move_check(ledger_path, result, base_commit):
    with open(ledger_path) as f:
        ledger = json.load(f)
    moves = ledger.get('moves', [])
    if not moves or moves[-1].get('to') != ledger.get('reference'):
        return ['the last move in %s must name the new reference as its "to"' % ledger_path]
    last = moves[-1]
    problems = []
    if last['to'] != base_commit:
        problems.append('a reference move names the parent commit %s, whose render this run compared against; it names %s' % (base_commit, last['to']))
    if result is not None:
        for key in ('peak_dbfs', 'rms_dbfs'):
            recorded = float(last.get(key, 'nan'))
            if not agrees(recorded, round(result[key], 1)):
                problems.append('%s records %s %s; measured from the old reference %s' % (ledger_path, key, last.get(key), shown(result[key])))
    return problems


def message_of(path):
    if not path:
        return ''
    with open(path) as f:
        return f.read()


def main():
    parser = argparse.ArgumentParser(description='sound ledger: renders compared by null residual, octave bands, onsets and exact items')
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('manifest')
    p.add_argument('render')
    p = sub.add_parser('same')
    p.add_argument('first')
    p.add_argument('second')
    p = sub.add_parser('compare')
    p.add_argument('base')
    p.add_argument('head')
    p.add_argument('--title', default='Sound ledger')
    p.add_argument('--message', default='')
    p.add_argument('--result', default='')
    p.add_argument('--summary', default='')
    p.add_argument('--gate', action='store_true')
    p.add_argument('--intended', default='')
    p.add_argument('--intended-at-base', default='')
    p = sub.add_parser('move-check')
    p.add_argument('ledger')
    p.add_argument('base_commit')
    p.add_argument('--result', default='')
    args = parser.parse_args()
    if args.command == 'manifest':
        m = manifest(args.render)
        print('%s: %s frames, %d grid rows, %d moves, %d clock bytes, %d saved files' % (
            args.render, m['output']['frames'] if m['output'] else 'no', len(m['grid']), len(m['moves']), len(m['clock']), len(m['saved'])))
        return 0
    if args.command == 'same':
        differences = same_render(args.first, args.second)
        for d in differences:
            print(d)
        return 1 if differences else 0
    if args.command == 'compare':
        result = compare(args.base, args.head)
        decision = verdict(result, message_of(args.message), new_intended_changes(args.intended_at_base, args.intended)) if args.gate else None
        text = summary(result, args.title, decision)
        if args.result:
            with open(args.result, 'w') as f:
                json.dump(dict(result, decision=decision), f, indent=1, default=str)
        if args.summary:
            with open(args.summary, 'a') as f:
                f.write(text)
        sys.stdout.write(text)
        return 1 if decision and not decision['pass'] else 0
    if args.command == 'move-check':
        result = None
        if args.result:
            with open(args.result) as f:
                result = json.load(f)
        problems = move_check(args.ledger, result, args.base_commit)
        for problem in problems:
            print(problem)
        return 1 if problems else 0
    return 2


if __name__ == '__main__':
    sys.exit(main())
