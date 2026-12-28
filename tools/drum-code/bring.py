#!/usr/bin/env python3
import argparse
import json
import pathlib
import re
import subprocess
import sys

HEADERS = ('fast', 'sine', 'own', 'curves', 'shapes', 'drums', 'passed')
SOURCE_FOLDER = 'instrument/sound'
DEVICE_RATE = '48000.0f'
PASSED_KEPT = ('#pragma once', 'enum { SND_PASSED_KITS', '#define SND_PASSED_KIT_NAME', '#define SND_PASSED_KIT_NUMBER', '#define SND_PASSED_KIT_DRUMS')
PAD_OF_DRUM = (0, 1, 2, 16, 11, 5, 6, 9, 18, 7, 10, 13)
LICENCE = """MIT License

Copyright (C) 2026 lanmower

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""
TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/', re.S)
MARK = '\x00'


def uncommented(text):
    def kept(match):
        token = match.group(0)
        return token if token[0] in '"\'' else MARK + '\n' * token.count('\n')

    lines = []
    for line in TOKEN.sub(kept, text).split('\n'):
        bare = line.replace(MARK, '').rstrip()
        if bare or (MARK not in line and lines and lines[-1]):
            lines.append(bare)
    return '\n'.join(lines).strip('\n') + '\n'


def logical_lines(text):
    pending = []
    for line in text.split('\n'):
        pending.append(line)
        if not line.endswith('\\'):
            yield '\n'.join(pending)
            pending = []


def passed_drums_only(text):
    kept = [line for line in logical_lines(text) if line.startswith(PASSED_KEPT)]
    if len(kept) != len(PASSED_KEPT):
        sys.exit('passed.h no longer has each of: ' + ', '.join(PASSED_KEPT))
    return '\n'.join(kept) + '\n'


def at_device_rate(text):
    changed, count = re.subn(r'^#define SND_RATE \S+$', '#define SND_RATE ' + DEVICE_RATE, text, flags=re.M)
    if count != 1:
        sys.exit('fast.h no longer defines SND_RATE exactly once')
    return changed


def listed(passed, macro):
    prefix = '#define ' + macro
    body = next(line for line in logical_lines(passed) if line == prefix or line.startswith(prefix + ' '))
    return re.findall(r'"[^"]*"|\d+', body[len(prefix):])


def empty_drums(drums, passed, kits):
    order = re.search(r'enum snd_drum_name\s*\{([^}]*)\}', drums).group(1)
    names = [item.strip() for item in order.split(',') if item.strip()]
    body = next(line for line in logical_lines(passed) if line.startswith('#define SND_PASSED_KIT_DRUMS'))
    rows = [row for row in body.split('\\\n') if '[SND_' in row]
    if len(rows) != kits:
        sys.exit('passed.h holds %d kit rows and names %d kits' % (len(rows), kits))
    empty = []
    for row in rows:
        silent = set()
        for part in re.split(r'(?=\[SND_[A-Z_]+\]\s*=)', row):
            name = re.match(r'\[(SND_[A-Z_]+)\]', part)
            shown = re.search(r'\.name\s*=\s*"([^"]*)"', part)
            if name and shown and shown.group(1) == 'Empty':
                silent.add(names.index(name.group(1)))
        empty.append(silent)
    return empty


def write_shelf_kits(repo, passed, drums):
    names = [name.strip('"') for name in listed(passed, 'SND_PASSED_KIT_NAME')]
    numbers = [int(number) for number in listed(passed, 'SND_PASSED_KIT_NUMBER')]
    if len(names) != len(numbers):
        sys.exit('passed.h names %d kits and numbers %d' % (len(names), len(numbers)))
    silent = empty_drums(drums, passed, len(names))
    for index, (name, number) in enumerate(zip(names, numbers)):
        folder = repo / 'assets' / 'factory-kits' / ('kit-%02d' % number)
        folder.mkdir(parents=True, exist_ok=True)
        slots = {str(pad): {'coded': {'kit': number, 'drum': drum}} for pad, drum in sorted((pad, drum) for drum, pad in enumerate(PAD_OF_DRUM)) if drum not in silent[index]}
        kit = {'name': name, 'sample_rate': 48000, 'base_note': 48, 'slots': slots}
        (folder / 'kit.json').write_text(json.dumps(kit, indent=1) + '\n')


def main():
    repo = pathlib.Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser()
    parser.add_argument('commit', help='the SMK-420 commit to copy from')
    parser.add_argument('--from', dest='checkout', default=str(repo.parent / 'smk37-instrument'))
    args = parser.parse_args()

    def git(*words):
        return subprocess.run(['git', '-C', args.checkout, *words], check=True, capture_output=True, text=True).stdout

    commit = git('rev-parse', '--verify', args.commit + '^{commit}').strip()
    out = repo / 'src' / 'dsp' / 'coded_drums'
    out.mkdir(parents=True, exist_ok=True)
    brought = {}
    for name in HEADERS:
        text = uncommented(git('show', '%s:%s/%s.h' % (commit, SOURCE_FOLDER, name)))
        if name == 'fast':
            text = at_device_rate(text)
        if name == 'passed':
            text = passed_drums_only(text)
            write_shelf_kits(repo, text, brought['drums'])
        brought[name] = text
        (out / (name + '.h')).write_text(text)
    (out / 'LICENSE').write_text(LICENCE)
    (out / 'SOURCE').write_text('AnEntrypoint/SMK-420 %s\nbrought by tools/drum-code/bring.py, not edited by hand\n' % commit)


if __name__ == '__main__':
    main()
