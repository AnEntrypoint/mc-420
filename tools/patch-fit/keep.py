#!/usr/bin/env python3
import json
import pathlib
import sys

FITS = pathlib.Path(__file__).resolve().parents[2] / 'tools' / 'shelf-bank' / 'fits.json'


def found_in(path):
    text = pathlib.Path(path).read_text()
    if text.lstrip().startswith('{'):
        return list(json.loads(text).values())
    return [json.loads(line[line.index('FIT {') + 4:]) for line in text.splitlines() if 'FIT {' in line]


def main(paths):
    kept = json.loads(FITS.read_text())
    for fit in (f for path in paths for f in found_in(path)):
        before = kept.get(fit['name'])
        if fit['lands'] and (not before or before['patch'] != fit['patch'] or fit['held_out'][1] < before['held_out'][1]):
            kept[fit['name']] = {name: fit[name] for name in ('patch', 'held_out', 'print', 'floor', 'dials')}
    FITS.write_text(json.dumps(kept, indent=1, sort_keys=True) + '\n')
    print('keep: %d fitted sounds' % len(kept))


if __name__ == '__main__':
    main(sys.argv[1:])
