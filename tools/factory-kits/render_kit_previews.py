import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import numpy as np
from scipy.ndimage import minimum_filter1d

from audio_dsp import SR, peak_dbfs, peak_loudness, read_wav, write_wav

VELOCITY = {"X": 127, "x": 100, "o": 72, "-": 45}
KEYS_ROOT_NOTE = 60
KEYS_RELEASE_S = 0.03
PREVIEW_CEILING_DBFS = -1.0
PREVIEW_DRIVE_PERCENTILE = 99.5
PREVIEW_DRIVE_TARGET_DBFS = -4.0
LIMITER_LOOKAHEAD_S = 0.002
LIMITER_RELEASE_S = 0.08
BARS = 8
STEPS = 16

GROOVES = {
    "edm": {
        "swing": 0.5,
        "tracks": {
            "kick": ["X...X...X...X..."] * 7 + ["X...X...X...X.X."],
            "clap": ["....X.......X..."] * 8,
            "snare": ["................"] * 4 + ["....o.......o..."] * 3 + ["....o.......o.oX"],
            "hat-closed": [".o.-.o.-.o.-.o.-"] * 8,
            "hat-open": ["..x...x...x...x."] * 8,
            "shaker": ["................"] * 4 + ["-.-.-.-.-.-.-.-."] * 4,
            "bass": ["................"] * 2 + ["..x...x...x..xx."] * 6,
            "perc-1": ["................"] * 2 + ["...........o...."] * 6,
            "perc-2": ["................"] * 4 + ["..........x...o."] * 4,
            "stab": ["................"] * 4 + ["...x.....x......"] * 4,
            "riser": ["................"] * 3 + ["X..............."] + ["................"] * 4,
            "crash": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "impact": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "tom-high": ["................"] * 7 + ["............x..."],
            "tom-mid": ["................"] * 7 + [".............x.."],
            "tom-low": ["................"] * 7 + ["..............x."],
        },
        "keys": [(bar, step, chord, 3, 100) for bar, chord in ((4, (57, 60, 64)), (5, (53, 57, 60)), (6, (55, 60, 64)), (7, (55, 59, 62))) for step in (0, 6, 10)],
    },
    "psytrance": {
        "swing": 0.5,
        "tracks": {
            "kick": ["X...X...X...X..."] * 8,
            "bass": [".xxx.xxx.xxx.xxx"] * 8,
            "hat-open": ["..x...x...x...x."] * 8,
            "hat-closed": [".o.o.o.o.o.o.o.o"] * 8,
            "clap": ["....X.......X..."] * 8,
            "snare": ["................"] * 4 + ["....o.......o..."] * 4,
            "ride": ["................"] * 4 + ["..o...o...o...o."] * 4,
            "perc-1": ["...........x...."] * 8,
            "perc-2": ["......o.......o."] * 8,
            "perc-4": ["................"] * 7 + ["............xxxx"],
            "fx-2": ["................"] * 3 + ["..............x."] + ["................"] * 4,
            "riser": ["................"] * 3 + ["X..............."] + ["................"] * 4,
            "crash": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "impact": ["................"] * 4 + ["X..............."] + ["................"] * 3,
        },
        "keys": [(bar, step, (note,), 1, 110 if step % 4 == 3 else 85) for bar in range(2, 8) for step, note in enumerate((54, None, 54, 66, None, 55, 54, None, 57, None, 54, 61, None, 62, 54, None)) if note],
    },
    "lofi": {
        "swing": 0.6,
        "tracks": {
            "kick": ["X.......x.X....."] * 3 + ["X.......x.X...x."] + ["X.......x.X....."] * 3 + ["X.....x...X....."],
            "snare": ["....X.......X..."] * 7 + ["....X.......X.-."],
            "rim": [".........-......"] * 8,
            "hat-closed": ["x.o.x.o.x.o.x.o."] * 8,
            "shaker": ["................"] * 4 + ["-.-.-.-.-.-.-.-."] * 4,
            "bass": ["X.......x......."] * 6 + ["................"] * 2,
            "fx-1": ["X..............."] + ["................"] * 3 + ["X..............."] + ["................"] * 3,
            "riser": ["................"] * 3 + ["........X......."] + ["................"] * 4,
            "crash": ["................"] * 4 + ["o..............."] + ["................"] * 3,
            "fx-2": ["................"] * 7 + ["............o..."],
        },
        "keys": [(bar, 0, chord, 16, 90) for bar, chord in enumerate(((50, 53, 57, 60, 64),) * 2 + ((55, 58, 62, 65, 69),) * 2 + ((58, 62, 65, 69),) * 2 + ((57, 61, 64, 67),) * 2)],
    },
    "boombap": {
        "swing": 0.58,
        "tracks": {
            "kick": ["X.......x.X....."] * 3 + ["X.....x...X..x.."] + ["X.......x.X....."] * 3 + ["X.....x...X....."],
            "snare": ["....X.......X..."] * 8,
            "hat-closed": ["x.o.x.o.x.o.x..."] * 8,
            "hat-open": ["..............o."] * 8,
            "bass": ["................"] * 2 + ["X.......x.X....."] * 6,
            "perc-1": ["................"] * 4 + ["....x.......x..."] * 4,
            "stab": ["................"] * 4 + ["X..............."] * 4,
            "fx-1": ["................"] * 3 + ["............X..."] + ["................"] * 4,
            "riser": ["................"] * 7 + ["........X......."],
        },
        "keys": [(bar, step, chord, hold, 95) for bar, chord in enumerate(((60, 63, 67, 70), (53, 56, 60, 63, 67), (56, 60, 63, 67), (55, 59, 62, 65)) * 2) for step, hold in ((0, 10), (10, 6))],
    },
    "percussive": {
        "swing": 0.54,
        "tracks": {
            "kick": ["X.....x...X....."] * 8,
            "snare": ["....X.......X..."] * 8,
            "rim": ["x..x..x...x.x..."] * 8,
            "hat-closed": ["x-o-x-o-x-o-x-o-"] * 8,
            "tom-low": ["......x.x......."] * 8,
            "tom-mid": ["..............x."] * 8,
            "tom-high": ["...o...........o"] * 4 + ["...o.......o.o.o"] * 4,
            "perc-1": ["................"] * 4 + ["x...x...x...x..."] * 4,
            "ride": ["................"] * 4 + ["x.o.x.x.o.x.o.x."] * 4,
            "clap": ["................"] * 4 + ["....x.......x..."] * 4,
            "riser": ["................"] * 3 + [".....X.........."] + ["................"] * 4,
            "impact": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "fx-1": ["................"] * 7 + ["........x......."],
        },
        "keys": [(bar, step, (note,), 2, 95) for bar in range(2, 8) for step, note in zip(range(0, 16, 2), ((60, 64, 67, 69, 67, 64, 62, 60) if bar % 2 == 0 else (62, 64, 67, 72, 69, 67, 64, 67)))],
    },
}


def step_seconds(tempo_bpm):
    return 60.0 / tempo_bpm / 4


def step_time(bar, step, tempo_bpm, swing):
    base = (bar * STEPS + step) * step_seconds(tempo_bpm)
    if step % 2 == 1:
        base += (swing - 0.5) * 2 * step_seconds(tempo_bpm)
    return base


def add_at(out, audio, start_s, gain):
    start = int(round(start_s * SR))
    end = min(len(out), start + len(audio))
    if end > start:
        out[start:end] += audio[: end - start] * gain


def keys_voice(sample, note, hold_s):
    rate = 2 ** ((note - KEYS_ROOT_NOTE) / 12)
    positions = np.arange(0, len(sample) - 1, rate)
    voice = np.interp(positions, np.arange(len(sample)), sample)
    hold = int(hold_s * SR)
    release = int(KEYS_RELEASE_S * SR)
    if hold < len(voice):
        tail = voice[hold: hold + release] * np.linspace(1.0, 0.0, min(release, len(voice) - hold))
        voice = np.concatenate([voice[:hold], tail])
    return voice


def render(kit_dir):
    with open(os.path.join(kit_dir, "kit.json")) as handle:
        kit = json.load(handle)
    groove = GROOVES[kit["kit"]]
    tempo = kit["tempo_bpm"]
    by_role = {entry["role"]: read_wav(os.path.join(kit_dir, entry["file"])) * entry["gain"] for entry in kit["slots"].values()}
    keys = read_wav(os.path.join(kit_dir, kit["keys"]["file"])) * kit["keys"]["gain"]
    length_s = BARS * STEPS * step_seconds(tempo) + 2.5
    out = np.zeros(int(length_s * SR))
    for role, bars in groove["tracks"].items():
        sample = by_role[role]
        for bar, pattern in enumerate(bars):
            for step, symbol in enumerate(pattern):
                if symbol in VELOCITY:
                    start = step_time(bar, step, tempo, groove["swing"])
                    if role == "riser":
                        start = min(start, (bar + 1) * STEPS * step_seconds(tempo) - len(sample) / SR)
                    add_at(out, sample, start, VELOCITY[symbol] / 127)
    for bar, step, notes, length_steps, velocity in groove["keys"]:
        for note in notes:
            voice = keys_voice(keys, note, length_steps * step_seconds(tempo))
            add_at(out, voice, step_time(bar, step, tempo, groove["swing"]), velocity / 127)
    end = int((BARS * STEPS * step_seconds(tempo) + 0.8) * SR)
    out = out[:end]
    fade = int(0.5 * SR)
    out[-fade:] *= np.linspace(1.0, 0.0, fade)
    return kit["kit"], out


def limited(x):
    level = np.percentile(np.abs(x), PREVIEW_DRIVE_PERCENTILE) + 1e-12
    x = x * 10 ** (PREVIEW_DRIVE_TARGET_DBFS / 20) / level
    ceiling = 10 ** (PREVIEW_CEILING_DBFS / 20)
    instant = np.minimum(1.0, ceiling / (np.abs(x) + 1e-12))
    lookahead = int(LIMITER_LOOKAHEAD_S * SR)
    instant = minimum_filter1d(instant, 2 * lookahead + 1, origin=0)
    step = 1.0 / (LIMITER_RELEASE_S * SR)
    gain = np.empty_like(instant)
    current = 1.0
    for n, target in enumerate(instant):
        current = target if target < current else min(target, current + step)
        gain[n] = current
    return np.clip(x * gain, -ceiling, ceiling)


def main(assets_root, preview_root):
    os.makedirs(preview_root, exist_ok=True)
    for name in sorted(os.listdir(assets_root)):
        kit_dir = os.path.join(assets_root, name)
        if not os.path.isfile(os.path.join(kit_dir, "kit.json")):
            continue
        kit_name, mix_down = render(kit_dir)
        raw_peak = peak_dbfs(mix_down)
        mixed = limited(mix_down)
        write_wav(os.path.join(preview_root, kit_name + ".wav"), mixed)
        print("{:11s} {:5.1f}s summed peak {:+.1f} dBFS before the preview limiter, loudest 3 s {:.1f} LUFS after".format(kit_name, len(mixed) / SR, raw_peak, peak_loudness(mixed, 3.0)))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
