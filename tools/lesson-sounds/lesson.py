import concurrent.futures
import math
import os
import re
import subprocess

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
RATE = 48000
BLOCK = 32
TEXT = os.path.join(HERE, "sounds.txt")
PATCH_HEADER = os.path.join(ROOT, "src/dsp/synth_patch.h")
OLD_HEADERS = ("shelf_sounds.h", "catalog_sounds.h")


class Wrong(Exception):
    pass


def _dials():
    text = open(PATCH_HEADER).read()
    enum = re.search(r"enum Dial : int \{(.*?)\};", text, re.S).group(1)
    names = [n.strip() for n in enum.replace("\n", " ").split(",") if n.strip() and n.strip() != "kDials"]
    shown = re.search(r"kNames\[kDials\] = \{(.*?)\};", text, re.S).group(1)
    shown = [s.lower().replace(" ", "_") for s in re.findall(r'"([^"]*)"', shown)]
    if len(names) != len(shown):
        raise Wrong("synth_patch.h names %d dials and shows %d" % (len(names), len(shown)))
    most = int(re.search(r"kMostPlaced = (\d+)", text).group(1))
    return names, shown, most


DIALS, SHOWN, MOST_PLACED = _dials()
CODE_OF = dict(zip(SHOWN, DIALS))
SHOWN_OF = dict(zip(DIALS, SHOWN))
ENGINES = "waves fold fm formant harmonic wavetable chord speech swarm noise particle string modal kick snare hat".split()
FILTERS = "ladder ob24 diode k35low band k35high notch comb".split()
SPEEDS = "free 8_bars 4_bars 2_bars 1/1 1/2 1/4 1/8 1/16 1/32".split()
DELAYS = "250_ms 1/32 1/16 1/8t 1/16. 1/8 1/4t 1/8. 1/4 1/4. 1/2".split()
ZONES = {"engine": ENGINES, "filter": FILTERS, "speed": SPEEDS, "dly_time": DELAYS}
SPANS = {"attack": (0.00390625, 4.0), "filt_att": (0.00390625, 4.0), "decay": (0.005, 10.0), "release": (0.005, 10.0),
         "filt_dec": (0.005, 10.0), "filt_rel": (0.005, 10.0), "late": (0.02, 3.0), "dies": (0.1, 8.0)}


def _between(lo, hi, x):
    return min(1.0, max(0.0, math.log(max(x, lo) / lo) / math.log(hi / lo)))


def place(dial, text):
    if dial not in CODE_OF:
        raise Wrong("no dial " + dial)
    if dial in ZONES and text in ZONES[dial]:
        return (ZONES[dial].index(text) + 0.5) / len(ZONES[dial])
    if text in ("on", "off"):
        return 1.0 if text == "on" else 0.0
    m = re.fullmatch(r"([+-]?[0-9.]+)([a-z%]*)", text)
    if not m:
        raise Wrong("no value %s for %s" % (text, dial))
    x, unit = float(m.group(1)), m.group(2)
    if unit == "":
        if not 0.0 <= x <= 1.0:
            raise Wrong("a place lies between 0 and 1: %s %s" % (dial, text))
        return x
    if unit in ("ms", "s") and dial in SPANS:
        return _between(*SPANS[dial], x / 1000.0 if unit == "ms" else x)
    if unit == "hz" and dial == "cutoff":
        return min(1.0, max(0.0, (12.0 * math.log2(x / 440.0) + 40.5) / 110.5))
    if unit == "hz" and dial == "free_rate":
        return _between(0.05, 20.0, x)
    if unit == "st" and dial == "interval":
        return 0.508 if x == 0 else 0.5 + x / 48.0
    if unit == "st" and dial == "pitch":
        return 0.5 + x / 48.0
    if unit == "st" and dial == "pitch_env":
        return 0.5 + math.copysign(0.5 * math.sqrt(min(1.0, abs(x) / 48.0)), x)
    if unit == "oct" and dial == "octave":
        return (x + 2.5) / 5.0
    if unit == "db" and dial == "level":
        return min(1.0, 0.8 * 10.0 ** (x / 60.0))
    if unit == "%" and dial in ("envelope", "vel_shape", "vel_morph", "vel_drive"):
        return 0.5 + x / 200.0
    if unit == "sub" and dial == "sub_noise":
        return 0.5 - x / 200.0
    if unit == "noise" and dial == "sub_noise":
        return 0.5 + x / 200.0
    if unit == "x" and dial == "length":
        return 0.5 + math.log2(x) / 6.0
    if unit == "%" and dial == "motion":
        return math.sqrt(x / 100.0)
    raise Wrong("the unit in %s does not belong to %s" % (text, dial))


class Sound:
    def __init__(self, family, name):
        self.family, self.name = family, name
        self.job, self.plays, self.keys, self.clicks = "", "", (36, 72), False
        self.bank, self.said, self.wants = [], {}, []
        self.placed = []

    def places(self, dial, value):
        if dial in self.said:
            raise Wrong(dial + " is placed twice")
        place(dial, value)
        self.said[dial] = value

    def settle(self, common):
        said = {**common.said, **self.said}
        self.placed = [(dial, place(dial, value)) for dial, value in said.items()]


class Phrase:
    def __init__(self, name, tempo):
        self.name, self.tempo, self.notes = name, tempo, []


def read(path=TEXT):
    sounds, phrases, common = [], {}, Sound("", "")
    family, sound, phrase = None, None, None
    for number, line in enumerate(open(path), 1):
        words = line.split()
        if not words:
            continue
        first, rest = words[0], words[1:]
        try:
            if first == "family":
                family, sound, phrase = " ".join(rest), None, None
            elif first == "all":
                sound, phrase = common, None
            elif first == "phrase":
                phrase, sound = Phrase(rest[0], float(rest[1])), None
                phrases[rest[0]] = phrase
            elif first == "sound":
                if family is None:
                    raise Wrong("a sound stands under a family")
                sound, phrase = Sound(family, " ".join(rest)), None
                sounds.append(sound)
            elif phrase is not None and first == "note":
                at, length = float(rest[0]), float(rest[1])
                phrase.notes += [(at, length, int(key), int(rest[3])) for key in rest[2].split("+")]
            elif sound is None:
                raise Wrong("no %s here" % first)
            elif first == "job":
                sound.job = " ".join(rest)
            elif first == "plays":
                sound.plays = rest[0]
            elif first == "keys":
                sound.keys = (int(rest[0]), int(rest[1]))
            elif first == "clicks":
                sound.clicks = True
            elif first == "bank":
                sound.bank = rest
            elif first == "want":
                sound.wants.append((rest[0], float(rest[1]), float(rest[2]), " ".join(rest[3:])))
            else:
                for dial, value in zip(words[::2], words[1::2], strict=True):
                    sound.places(dial, value)
        except (Wrong, IndexError, ValueError) as why:
            raise Wrong("%s:%d: %s" % (path, number, why))
    for sound in sounds:
        sound.settle(common)
    return sounds, phrases


def old_sounds():
    found = []
    for header in OLD_HEADERS:
        text = open(os.path.join(ROOT, "src/dsp", header)).read()
        for family, name, body, bank in re.findall(r'\{"([^"]+)", "([^"]+)", \{((?:\{[^}]*\},? ?)+)\}, \d+, Bank\{([^}]*)\}\}', text):
            s = Sound(family, name)
            s.placed = [(SHOWN_OF[d], float(v)) for d, v in re.findall(r"\{(\w+), ([0-9.]+)f\}", body)]
            s.bank = [SHOWN_OF[b.strip()] for b in bank.split(",")]
            found.append(s)
    return found


def bench_path():
    return os.environ.get("PATCH_BENCH", os.path.join(ROOT, "build-bench/patch_bench"))


def samples(seconds):
    return -(-int(round(seconds * RATE)) // BLOCK) * BLOCK


def ask(placed, clips, tempo):
    words = ["%g" % tempo, str(len(placed))]
    words += ["%s %.6f" % p for p in placed]
    words.append(str(len(clips)))
    for seconds, notes in clips:
        words.append("%.6f %d" % (seconds, len(notes)))
        words += ["%.6f %.6f %d %d" % n for n in notes]
    return " ".join(words) + "\n"


def render(jobs, workers=None):
    def one(job):
        done = subprocess.run([bench_path(), "--serve"], input=ask(*job).encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if done.returncode:
            raise Wrong(done.stderr.decode()[-400:])
        x = np.frombuffer(done.stdout, dtype=np.float32)
        lengths = [samples(seconds) for seconds, _ in job[1]]
        if sum(lengths) != len(x):
            raise Wrong("the bench gave %d samples, %d were asked" % (len(x), sum(lengths)))
        return [part.astype(np.float64) for part in np.split(x, np.cumsum(lengths)[:-1])]

    with concurrent.futures.ThreadPoolExecutor(workers or os.cpu_count() or 1) as pool:
        return list(pool.map(one, jobs))
