#!/usr/bin/env python3
import importlib.util
import json
import math
import pathlib
import re
import subprocess
import sys

FAMILIES = ['PSY', 'PSYDUB', 'ROOTS', 'DEEP']
FIRST = 25
SLOTS = 64
FEEDBACK = {
    'REED': -41.6, 'LOW TIDE': -38.7, 'DUST': -38.2, 'BLOB': -38.0, 'SKIN NOTE': -37.1,
    'SWEEP': -36.8, 'BUBBLE': -36.3, 'TALKER': -36.0, 'SLOW BLOCK': -35.2, 'CELLS': -34.5,
    'FAR HORN': -34.2, 'ORGAN BED': -34.1, 'TINE': -32.9, 'ROUND SING': -32.4, 'CHATTER': -32.2,
    'SIREN': -9.0, 'SLIDER': -13.8, 'SHORT PAIR': -13.9,
}


def calibrate(placed, name, level):
    if name not in FEEDBACK:
        return placed
    def set_dial(dial, value):
        for i, (found, _) in enumerate(placed):
            if found == dial:
                placed[i] = (dial, clamp(value))
                return
        placed.append((dial, clamp(value)))
    def add_dial(dial, amount):
        for i, (found, value) in enumerate(placed):
            if found == dial:
                placed[i] = (dial, clamp(value + amount))
                return
        placed.append((dial, clamp(amount)))
    error = -20.0 - FEEDBACK[name]
    gain = 10 ** (error / 20)
    if error < 0:
        set_dial('Level', level * gain)
        return placed
    doublings = min(3.6, math.log2(gain))
    add_dial('Width', doublings * 0.28)
    add_dial('Drive', doublings * 0.24)
    set_dial('Level', 1.0)
    return placed


def family_module(checkout, family):
    path = checkout / 'instrument' / 'listen' / 'patch' / 'families' / (family.lower() + '.py')
    spec = importlib.util.spec_from_file_location('shelf_family_' + family.lower(), str(path))
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(module)
    return module


def between(lo, hi, value):
    if value <= lo:
        return 0.0
    if value >= hi:
        return 1.0
    return min(1.0, max(0.0, math.log(value / lo) / math.log(hi / lo)))


def clamp(value):
    return min(1.0, max(0.0, float(value)))


def placements(patch, level):
    tone = patch.get('tone', {})
    wave = patch.get('wave', 0)
    placed = [
        ('Width', clamp((patch.get('width', 1) - 1) / 6)),
        ('Motion', clamp(patch.get('motion', 0))),
        ('MotionSpeed', clamp(patch.get('speed', 0) / 23)),
        ('Envelope', clamp(0.5 + patch.get('contour', 0) / 144)),
        ('Bite', clamp(tone.get('bite', 0))),
        ('SubNoise', clamp(0.5 + 0.5 * (tone.get('noise', 0) - tone.get('sub', 0)))),
        ('Interval', clamp(0.5 + patch.get('interval', 0) / 48)),
        ('Glide', clamp(0.55 + 0.4 * patch.get('glide', 0)) if patch.get('glide', 0) > 0 else 0.0),
        ('Attack', between(0.00390625, 4, min(patch.get('attack', 0.00390625), 0.15))),
        ('Decay', between(0.005, 10, patch.get('decay', 0.005))),
        ('Sustain', clamp(patch.get('sustain', 0) or max(patch.get('open_sustain', 0), 0.8))),
        ('Release', between(0.005, 10, patch.get('release', 0.005))),
        ('Cutoff', clamp((patch.get('cutoff', 60) - 28.5) / 110.5)),
        ('Resonance', clamp(patch.get('resonance', 0))),
        ('Drive', clamp((patch.get('push', 0.8) - 0.8) / 1.8)),
        ('Level', level),
        ('FilterAttack', between(0.00390625, 4, patch.get('open_attack', 0.00390625))),
        ('FilterDecay', between(0.005, 10, patch.get('open_decay', 0.005))),
        ('FilterSustain', clamp(patch.get('open_sustain', 0))),
        ('KeyFollow', clamp(patch.get('track', 0))),
        ('Velocity', clamp(patch.get('press', 0))),
        ('ToPan', 1.0 if patch.get('motion_pan', 0) > 0 else 0.0),
        ('MotionAnyStart', 1.0 if patch.get('restart', 0) else 0.0),
        ('TiedGlide', 1.0 if patch.get('mono', 0) else 0.0),
        ('HeldBack', clamp(patch.get('motion_shape', 0))),
        ('StrengthToShape', clamp(patch.get('motion_pitch', 0))),
        ('StrengthToMorph', clamp(patch.get('motion_duty', 0))),
        ('StrengthToDrive', clamp(patch.get('motion_bite', 0))),
    ]
    kept = [(name, value) for name, value in placed if value > 0.0]
    kept.extend((name, 1.0 if i == wave else 0.0) for i, name in enumerate(('WaveSine', 'WaveSawDown', 'WaveSawUp', 'WaveSquare', 'WaveRandom')))
    return kept


def dial_names():
    repo = pathlib.Path(__file__).resolve().parents[2]
    text = subprocess.check_output(['git', '-C', str(repo), 'show', 'HEAD:src/dsp/synth_patch.h'], text=True)
    body = re.search(r'enum Dial : int \{(.*?)kDials', text, re.S).group(1)
    return set(re.findall(r'[A-Za-z][A-Za-z0-9_]*', body))


def main(checkout, out):
    checkout = pathlib.Path(checkout)
    known = dial_names()
    listed = json.loads((checkout / 'instrument' / 'listen' / 'patch' / 'list.json').read_text())
    bounds = json.loads((checkout / 'instrument' / 'listen' / 'patch' / 'bounds.json').read_text())
    shipped = json.loads((pathlib.Path(__file__).resolve().parents[2] / 'web' / 'shelf.json').read_text())
    modules = {name: family_module(checkout, name) for name in FAMILIES}
    passed = {entry['number']: entry for entry in listed['sounds'] if entry['state'] == 'passed'}
    canonical = {entry['number'] for entry in shipped['sounds']}
    if not canonical.issubset(set(passed)):
        sys.exit('shelf bank: web/shelf.json names a sound that is not passed in the SMK list')
    rows = []
    used = set()
    for slot in range(SLOTS):
        number = FIRST + slot
        family = FAMILIES[slot // 16]
        entry = passed.get(number) if number in canonical else None
        if entry is None:
            name = 'EMPTY%02d' % number
            placed = [('Level', 0.0)]
        else:
            name = entry['name'][:10].upper()
            while name in used:
                name = (name[:8] + '%02d' % (number % 100))[:10]
            made = modules[entry['family']].SOUNDS[entry['name']]
            key = entry['family'].lower() + ' ' + entry['name']
            heard = sum(bounds[key]['hard level']) / 2
            level = clamp(0.8 * 10 ** ((-18.0 - heard) / 60))
            placed = calibrate(placements(made['patch'], level), name, level)
        used.add(name)
        body = ', '.join('{%s, %.6ff}' % (dial, value) for dial, value in placed if dial in known)
        live = [(dial, value) for dial, value in placed if dial in known]
        rows.append('    {"%s", "%s", {%s}, %d}' % (family, name, body, len(live)))
    text = '#ifndef ALOOP_SHELF_SOUNDS_H\n#define ALOOP_SHELF_SOUNDS_H\n\n#include "synth_patch.h"\n\nnamespace aloop {\nnamespace synthpatch {\n\ninline constexpr Sound kShelfSounds[%d] = {\n%s\n};\n\n}\n}\n#endif\n' % (SLOTS, ',\n'.join(rows))
    pathlib.Path(out).write_text(text)
    print('shelf bank: %d slots, %d canonical sounds' % (SLOTS, len(canonical)))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
