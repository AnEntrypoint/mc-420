#!/usr/bin/env python3
import json
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
WANTED_DB = -16.0
MOST_DB = 30.0
NEAR_DB = 0.25


def main(checkout, build, turns):
    levels_at = REPO / 'tools' / 'shelf-bank' / 'levels.json'
    bank = REPO / 'src' / 'dsp' / 'shelf_sounds.h'
    names = {}
    for entry in json.loads((pathlib.Path(checkout) / 'instrument' / 'listen' / 'patch' / 'list.json').read_text())['sounds']:
        names[entry['number'] - 25] = entry['name']
    for turn in range(turns):
        subprocess.run([sys.executable, str(REPO / 'tools' / 'shelf-bank' / 'build.py'), checkout, str(bank)], check=True)
        subprocess.run(['cmake', '--build', build, '--target', 'synth_patch_sound'], check=True, stdout=subprocess.DEVNULL)
        said = subprocess.run([str(pathlib.Path(build) / 'aloop' / 'synth_patch_sound'), 'levels'], capture_output=True, text=True).stdout
        heard = {int(slot): float(db) for slot, db in re.findall(r'^level (\d+) (-?[\d.]+)$', said, re.M) if int(slot) in names}
        levels = json.loads(levels_at.read_text())
        furthest = 0.0
        for slot, db in heard.items():
            furthest = max(furthest, abs(WANTED_DB - db))
            if abs(WANTED_DB - db) < NEAR_DB:
                continue
            levels[names[slot]] = round(min(MOST_DB, levels.get(names[slot], 0.0) + WANTED_DB - db), 2)
        print('level: turn %d, %d sounds, furthest from %.0f dBFS %.2f dB' % (turn + 1, len(heard), WANTED_DB, furthest))
        if furthest < 0.3:
            return
        levels_at.write_text(json.dumps(levels, indent=1, sort_keys=True) + '\n')
    subprocess.run([sys.executable, str(REPO / 'tools' / 'shelf-bank' / 'build.py'), checkout, str(bank)], check=True)


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 5)
