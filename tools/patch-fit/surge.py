import importlib.util
import pathlib
import re
import subprocess
import sys

import numpy as np

from sound import RATE

REPO = pathlib.Path(__file__).resolve().parents[2]
BLOCK = 32
WANTED_DB, REST_DB = -16.0, 0.8


def bank():
    spec = importlib.util.spec_from_file_location('shelf_bank_build', str(REPO / 'tools' / 'shelf-bank' / 'build.py'))
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(module)
    return module


def mark_of(patch):
    return bank().mark_of(patch)


def dial_words():
    text = (REPO / 'src' / 'dsp' / 'synth_patch.h').read_text()
    names = re.findall(r'[A-Za-z][A-Za-z0-9_]*', re.search(r'enum Dial : int \{(.*?)kDials', text, re.S).group(1))
    shown = re.findall(r'"([^"]+)"', re.search(r'kNames\[kDials\] = \{(.*?)\};', text, re.S).group(1))
    return {name: word.lower().replace(' ', '_') for name, word in zip(names, shown, strict=True)}


class Synth:
    def __init__(self, program, tempo=120):
        self.words, self.tempo = dial_words(), tempo
        self.server = subprocess.Popen([str(program), '--serve'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)

    def play(self, dials, clips):
        line = [self.tempo, len(dials)]
        for name, place in dials.items():
            line += [self.words[name], '%.5f' % place]
        line.append(len(clips))
        for seconds, notes in clips:
            line += [seconds, len(notes)]
            for note in notes:
                line += note
        self.server.stdin.write((' '.join(map(str, line)) + '\n').encode())
        self.server.stdin.flush()
        sounds = []
        for seconds, _ in clips:
            count = -(-round(seconds * RATE) // BLOCK) * BLOCK
            said = self.server.stdout.read(4 * count)
            if len(said) != 4 * count:
                raise RuntimeError('patch_bench stopped at: ' + ' '.join(map(str, line)))
            sounds.append(np.frombuffer(said, np.float32))
        return sounds


def level_clip(kind):
    keys = (48,) if kind in ('bass', 'lead') else (48, 60, 67)
    return (1.0, [(0, 1.0, key, 100) for key in keys])


def level_wanted(x):
    fifth = len(x) // 5
    loudest = max(10 * np.log10(float((x[k * fifth:(k + 1) * fifth] ** 2).mean()) + 1e-12) for k in range(5))
    return WANTED_DB - loudest
