#!/usr/bin/env python3
import hashlib
import importlib.util
import json
import math
import pathlib
import re
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
FAMILIES = ['PSY', 'PSYDUB', 'ROOTS', 'DEEP']
FIRST = 25
SLOTS = 64
STEPS = [0.0, 32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125]
WAVES = ('WaveSine', 'WaveSawDown', 'WaveSawUp', 'WaveSquare', 'WaveRandom')
ENGINES = 16
FM_ENGINE = 2
FILTER_REACH = 27.6
PITCH_REACH = 12.0
BITE_REACH = 0.5
ENVELOPE_REACH = 192.0
FM_BITE = 0.35
LEVEL_AT_REST = 0.8
LEVEL_ROOM_DB = 60 * math.log10(1 / LEVEL_AT_REST)
DRIVE_REACH_DB = 24.0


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
    return math.log(value / lo) / math.log(hi / lo)


def clamp(value):
    return min(1.0, max(0.0, float(value)))


def rate(patch):
    beats = patch.get('beats', 0)
    if beats:
        step = min(range(1, len(STEPS)), key=lambda k: abs(math.log(STEPS[k] / beats)))
        return [('MotionSpeed', (step + 0.5) / len(STEPS))]
    return [('MotionSpeed', 0.5 / len(STEPS)), ('MotionRate', between(0.05, 20.0, patch.get('speed', 0.3)))]


def motion(patch):
    turned = patch.get('motion', 0)
    asked = {
        'ToFilter': abs(patch.get('motion_open', 0)) / FILTER_REACH,
        'ToShape': max(patch.get('motion_shape', 0), patch.get('motion_duty', 0)),
        'ToPitch': abs(patch.get('motion_pitch', 0)) / PITCH_REACH,
        'ToLevel': patch.get('motion_level', 0),
        'ToBite': patch.get('motion_bite', 0) / BITE_REACH,
        'ToWidth': patch.get('motion_width', 0),
    }
    depths = {name: turned * share for name, share in asked.items() if turned * share > 0}
    if not depths:
        return [('Motion', 0.0), ('ToFilter', 0.0), ('ToShape', 0.0)]
    alike = lambda depth: [name for name, own in depths.items() if 0.5 <= own / depth <= 2.0]
    depth = max(depths.values(), key=lambda each: (len(alike(each)), each))
    moved = set(alike(depth))
    placed = [('Motion', math.sqrt(clamp(depth)))]
    placed.extend((name, 1.0 if name in moved else 0.0) for name in ('ToFilter', 'ToShape'))
    placed.extend((name, 1.0) for name in ('ToPitch', 'ToLevel', 'ToBite', 'ToWidth') if name in moved)
    if patch.get('motion_pan', 0):
        placed.append(('ToPan', 1.0))
    return placed


def source(patch):
    sine, saw, pulse, bite = (patch.get(name, 0) for name in ('sine', 'saw', 'pulse', 'bite'))
    if sine > saw + pulse:
        still = bite * FM_BITE * 0.4 * (1.0 - patch.get('strike', 0))
        return [('Engine', (FM_ENGINE + 0.5) / ENGINES), ('Harmonics', 0.5), ('Shape', clamp(still)), ('Morph', 0.5), ('StrikeShape', clamp(bite * FM_BITE - still))]
    return [('Bite', clamp(bite)), ('StrikeShape', clamp(patch.get('strike', 0) * bite * FM_BITE))]


def placements(patch, gain):
    level = clamp(LEVEL_AT_REST * 10 ** (min(gain, LEVEL_ROOM_DB) / 60))
    lift = max(0.0, gain - LEVEL_ROOM_DB) / DRIVE_REACH_DB
    glides = patch.get('mono', 0)
    placed = source(patch) + motion(patch) + rate(patch) + [
        ('Width', clamp((patch.get('width', 1) - 1) / 6)),
        ('Envelope', clamp(0.5 + patch.get('contour', 0) / ENVELOPE_REACH)),
        ('SubNoise', clamp(0.5 + 0.5 * (min(1.0, patch.get('noise', 0)) - patch.get('sub', 0)))),
        ('Interval', clamp(0.5 + patch.get('interval', 0) / 48)),
        ('Glide', clamp(0.5 + max(0.0, (math.log2(2.0 * patch['glide']) + 8.0) / 10.0) / 1.4) if glides and patch.get('glide', 0) else 0.5 if glides else 0.0),
        ('Attack', between(0.00390625, 4, patch.get('attack', 0))),
        ('Decay', between(0.005, 10, patch.get('decay', 0))),
        ('Sustain', clamp(patch.get('sustain', 0))),
        ('Release', between(0.005, 10, patch.get('release', 0))),
        ('Cutoff', clamp((patch.get('cutoff', 60) - 28.5) / 110.5)),
        ('Resonance', clamp(patch.get('resonance', 0))),
        ('Drive', clamp((patch.get('push', 0.8) - 0.8) / 1.8 + lift)),
        ('Level', level),
        ('FilterAttack', between(0.00390625, 4, patch.get('open_attack', 0))),
        ('FilterDecay', between(0.005, 10, patch.get('open_decay', 0))),
        ('FilterSustain', clamp(patch.get('open_sustain', 0))),
        ('FilterRelease', between(0.005, 10, patch.get('open_decay', 0))),
        ('KeyFollow', clamp(patch.get('track', 0))),
        ('Velocity', clamp(patch.get('press', 0))),
        ('Space', 0.0),
        ('MotionAnyStart', 1.0 if patch.get('motion', 0) and not patch.get('restart', 0) else 0.0),
        ('MotionLate', between(0.02, 3.0, patch.get('grow', 0)) if patch.get('motion', 0) else 0.0),
        ('TiedGlide', 1.0 if glides else 0.0),
        ('StrikePuff', clamp(patch.get('puff', 0) * patch.get('noise', 0))),
        (WAVES[patch.get('wave', 0)], 1.0),
    ]
    at_rest = {'Width', 'Glide', 'Bite', 'MotionAnyStart', 'MotionLate', 'TiedGlide', 'StrikePuff', 'StrikeShape', 'Velocity', 'KeyFollow'}
    return [(name, value) for name, value in placed if value > 0.0 or name not in at_rest]


def mark_of(patch):
    return hashlib.sha256(json.dumps(patch, sort_keys=True).encode()).hexdigest()[:12]


def fitted(fit, gain):
    return list(fit['dials'].items()) + [('Level', clamp(LEVEL_AT_REST * 10 ** (gain / 60)))]


def dials():
    text = (REPO / 'src' / 'dsp' / 'synth_patch.h').read_text()
    names = re.findall(r'[A-Za-z][A-Za-z0-9_]*', re.search(r'enum Dial : int \{(.*?)kDials', text, re.S).group(1))
    return set(names), int(re.search(r'kMostPlaced = (\d+)', text).group(1))


def main(checkout, out):
    checkout = pathlib.Path(checkout)
    known, room = dials()
    listed = json.loads((checkout / 'instrument' / 'listen' / 'patch' / 'list.json').read_text())
    shipped = json.loads((REPO / 'web' / 'shelf.json').read_text())
    levels = json.loads((REPO / 'tools' / 'shelf-bank' / 'levels.json').read_text())
    fits = json.loads((REPO / 'tools' / 'shelf-bank' / 'fits.json').read_text())
    banks = json.loads((REPO / 'tools' / 'shelf-bank' / 'banks.json').read_text())
    modules = {name: family_module(checkout, name) for name in FAMILIES}
    passed = {entry['number']: entry for entry in listed['sounds'] if entry['state'] == 'passed'}
    canonical = {entry['number'] for entry in shipped['sounds']}
    if not canonical.issubset(set(passed)):
        sys.exit('shelf bank: web/shelf.json names a sound that is not passed in the SMK list')
    rows, used, unmeasured, stale = [], set(), [], []
    for slot in range(SLOTS):
        number = FIRST + slot
        family = FAMILIES[slot // 16]
        entry = passed.get(number) if number in canonical else None
        if entry is None:
            name, placed = 'EMPTY%02d' % number, [('Level', 0.0)]
        else:
            name = entry['name'][:10].strip().upper()
            while name in used:
                name = name[:8] + '%02d' % number
            made = modules[entry['family']].SOUNDS[entry['name']]
            if entry['name'] not in levels:
                unmeasured.append(entry['name'])
            fit = fits.get(entry['name'])
            if fit and fit['patch'] != mark_of(made['patch']):
                stale.append(entry['name'])
                fit = None
            gain = levels.get(entry['name'], 0.0)
            placed = fitted(fit, gain) if fit else placements(made['patch'], gain)
        used.add(name)
        strange = [dial for dial, _ in placed if dial not in known]
        twice = len(placed) - len({dial for dial, _ in placed})
        if strange or twice or len(placed) > room:
            sys.exit('shelf bank: %s places unknown dials %s, %d twice, %d where %d fit' % (name, strange, twice, len(placed), room))
        bank = banks.get(name, ['Engine', 'Harmonics', 'Shape', 'Morph', 'Cutoff', 'Resonance', 'Contour', 'Space'])
        if len(bank) != 8 or len(set(bank)) != 8 or any(dial not in known for dial in bank):
            sys.exit('shelf bank: %s has no bank of eight known distinct dials' % name)
        rows.append('    {"%s", "%s", {%s}, %d, Bank{%s}}' % (family, name, ', '.join('{%s, %.6ff}' % each for each in placed), len(placed), ', '.join(bank)))
    text = '#ifndef ALOOP_SHELF_SOUNDS_H\n#define ALOOP_SHELF_SOUNDS_H\n\n#include "synth_patch.h"\n\nnamespace aloop {\nnamespace synthpatch {\n\ninline constexpr Sound kShelfSounds[%d] = {\n%s\n};\n\n}\n}\n#endif\n' % (SLOTS, ',\n'.join(rows))
    pathlib.Path(out).write_text(text)
    print('shelf bank: %d slots, %d canonical sounds, not measured yet: %s' % (SLOTS, len(canonical), ', '.join(unmeasured) or 'none'))
    print('shelf bank: %d fitted, fitted to an older patch and so converted plainly again: %s' % (len(fits) - len(stale), ', '.join(stale) or 'none'))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
