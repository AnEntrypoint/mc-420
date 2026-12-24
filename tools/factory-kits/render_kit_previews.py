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
            "kick": ["X...X...X...X..."] * 3 + ["X...X...X...X.x."] + ["....X...X...X..."] + ["X...X...X...X..."] * 2 + ["X...X...X...X..."],
            "kick-2": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "snare-2": ["................"] * 2 + ["....X.......X..."] * 6,
            "snare": ["................"] * 4 + ["....o.......o..."] * 3 + ["....o.......o..."],
            "ghost-snare": ["................"] * 4 + [".........-....-."] * 4,
            "snare-3": ["................"] * 3 + ["..............x."] + ["................"] * 4,
            "hat-closed": ["x-o-x-o-x-o-x-o-"] * 8,
            "hat-open": ["................"] * 2 + ["..x...x...x...x."] * 6,
            "hat-half": ["................"] * 7 + ["..............o."],
            "ride": ["................"] * 4 + ["o...o...o...o..."] * 4,
            "crash": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "cross-stick": ["................"] * 2 + ["...o..o....o..o."] * 2 + ["................"] * 4,
            "shaker": ["................"] * 4 + ["-.-.-.-.-.-.-.-."] * 4,
            "perc-1": ["................"] * 4 + ["......o.......o."] * 3 + ["......o...o.o.o."],
            "perc-2": ["................"] * 4 + ["....-.......-..."] * 4,
            "perc-3": ["................"] * 4 + ["o..o..o...o.o..."] * 4,
            "bass-1": ["................"] * 2 + ["..x...x...x....."] * 6,
            "bass-2": ["................"] * 2 + ["..............x."] * 6,
            "tonal": ["................"] * 2 + ["o.....o...o....."] * 2 + ["................"] * 4,
            "tom-high": ["................"] * 7 + ["............x..."],
            "tom-mid": ["................"] * 7 + [".............x.."],
            "tom-low": ["................"] * 7 + ["...............x"],
        },
        "keys": [(bar, step, chord, 3, 96) for bar, chord in ((4, (57, 60, 64, 67)), (5, (53, 57, 60, 64)), (6, (55, 60, 64, 67)), (7, (55, 59, 62, 67))) for step in (0, 6, 10)],
    },
    "psytrance": {
        "swing": 0.5,
        "tracks": {
            "kick": ["X...X...X...X..."] * 4 + ["....X...X...X..."] + ["X...X...X...X..."] * 3,
            "kick-2": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "bass-1": [".xxx.xxx.xxx.xxx"] * 3 + [".xxx.xxx.xxx.x.."] + [".xxx.xxx.xxx.xxx"] * 3 + [".xxx.xxx.xx....."],
            "bass-2": ["................"] * 3 + ["..............x."] + ["................"] * 3 + ["...........x.x.."],
            "tonal": ["................"] * 3 + ["...............x"] + ["................"] * 3 + ["...............x"],
            "hat-closed": [".o.o.o.o.o.o.o.o"] * 8,
            "hat-open": ["..x...x...x...x."] * 8,
            "ride-bell": ["................"] * 4 + ["..-...-...-...-."] * 4,
            "snare-2": ["................"] * 2 + ["....X.......X..."] * 6,
            "snare": ["................"] * 4 + ["....o.......o..."] * 4,
            "ghost-snare": ["................"] * 4 + ["...........-...-"] * 4,
            "snare-3": ["................"] * 7 + ["............x..."],
            "rimshot": ["................"] * 4 + ["..........o....."] * 4,
            "perc-1": ["...........x...."] * 8,
            "perc-2": ["................"] * 2 + ["......o.......o."] * 6,
            "perc-3": ["................"] * 4 + [".......-.......-"] * 4,
            "crash": ["................"] * 4 + ["X..............."] + ["................"] * 3,
            "tom-low": ["................"] * 7 + ["..............x."],
            "tom-mid": ["................"] * 7 + ["............x..."],
            "tom-high": ["................"] * 7 + [".............o.o"],
        },
        "keys": [(bar, 0, chord, 16, 80) for bar, chord in ((4, (54, 57, 61, 64)), (5, (50, 54, 57, 61)), (6, (52, 56, 59, 64)), (7, (49, 54, 57, 61)))],
    },
    "lofi": {
        "swing": 0.6,
        "tracks": {
            "kick": ["X.......x.X....."] * 3 + ["X.......x.X....."] + ["X.......x.X....."] * 3 + ["X.....x...X....."],
            "kick-2": ["................"] * 3 + ["..............o."] + ["................"] * 4,
            "snare": ["....X.......X..."] * 8,
            "ghost-snare": ["......-......-.-"] * 8,
            "snare-3": ["o.......o......."] * 8,
            "cross-stick": ["................"] * 4 + ["..........-....."] * 4,
            "hat-closed": ["x.o.x.o.x.o.x.o."] * 4 + ["................"] * 4,
            "ride": ["................"] * 4 + ["x...x.ox...x.o.."] * 4,
            "hat-pedal": ["................"] * 4 + ["....o.......o..."] * 4,
            "hat-half": ["................"] * 3 + ["..............o."] + ["................"] * 4,
            "shaker": ["................"] * 4 + ["..-...-...-...-."] * 4,
            "perc-1": ["................"] * 6 + ["....-.......-..."] * 2,
            "perc-2": ["................"] * 2 + ["....o.......o..."] * 2 + ["................"] * 4,
            "perc-3": ["o..............."] + ["................"] * 3 + ["o..............."] + ["................"] * 3,
            "crash": ["................"] * 4 + ["o..............."] + ["................"] * 3,
            "bass-1": ["X.......x......."] * 8,
            "bass-2": ["..........x....."] * 8,
            "tonal": ["o..............."] * 2 + ["................"] * 6,
            "tom-high": ["................"] * 7 + ["............o..."],
            "tom-mid": ["................"] * 7 + [".............o.."],
            "tom-low": ["................"] * 7 + ["..............o."],
        },
        "keys": [(bar, 0, chord, 16, 88) for bar, chord in enumerate((None, None, (55, 58, 62, 65, 69), (55, 58, 62, 65, 69), (58, 62, 65, 69), (58, 62, 65, 69), (57, 61, 64, 67), (57, 61, 64, 67))) if chord],
    },
    "boombap": {
        "swing": 0.58,
        "tracks": {
            "kick": ["X.......x.X....."] * 3 + ["X.....x...X..x.."] + ["X.......x.X....."] * 3 + ["X.....x...X....."],
            "snare": ["....X.......X..."] * 7 + ["....X..........."],
            "snare-3": ["................"] * 7 + ["............X..."],
            "snare-2": ["................"] * 4 + ["....o.......o..."] * 4,
            "ghost-snare": ["................"] * 2 + [".......-.-....-."] * 6,
            "rimshot": ["................"] * 7 + ["...............o"],
            "hat-closed": ["x.o.x.o.x.o.x..."] * 8,
            "hat-open": ["..............o."] * 8,
            "hat-half": ["................"] * 3 + ["......o........."] + ["................"] * 3 + ["......o........."],
            "perc-1": ["................"] * 4 + ["....-.......-..."] * 4,
            "perc-2": ["................"] * 6 + ["......o......o.."] * 2,
            "crash": ["................"] * 4 + ["x..............."] + ["................"] * 3,
            "bass-1": ["................"] * 2 + ["X.......x.X....."] * 6,
            "bass-2": ["................"] * 2 + ["..............x."] * 6,
            "tonal": ["o..............."] * 2 + ["................"] * 6,
        },
        "keys": [(bar, step, chord, hold, 92) for bar, chord in enumerate((None, None, (51, 55, 58, 62), (56, 60, 63, 67), (55, 58, 62, 65), (55, 59, 62, 65), (51, 55, 58, 62), (56, 60, 63, 67))) if chord for step, hold in ((0, 10), (10, 6))],
    },
    "percussive": {
        "swing": 0.54,
        "tracks": {
            "kick": ["X.....x...X....."] * 8,
            "snare": ["....X.......X..."] * 8,
            "ghost-snare": ["..-..-.-...-..-."] * 8,
            "cross-stick": ["x.....x.....x...", "....x...x......."] * 4,
            "hat-closed": ["x-o-x-o-x-o-x-o-"] * 8,
            "tom-mid": ["................"] * 2 + ["......o.x.....x."] * 6,
            "tom-high": ["................"] * 4 + ["...o...o...o.o.o"] * 4,
            "tom-low": ["................"] * 3 + ["............o.o."] + ["................"] * 3 + ["............o.o."],
            "kick-2": ["................"] * 4 + ["..............o."] * 4,
            "ride-bell": ["................"] * 4 + ["x...x.x...x.x..."] * 4,
            "ride": ["................"] * 4 + ["..o.....o.....o."] * 4,
            "crash": ["o..............."] + ["................"] * 3 + ["o..............."] + ["................"] * 3,
            "rimshot": ["................"] * 2 + ["..x.....x..x...."] * 2 + ["................"] * 4,
            "snare-3": ["................"] * 7 + ["............x.x."],
            "hat-half": ["................"] * 4 + ["o.......o......."] * 4,
            "perc-1": ["................"] * 4 + ["o.....o...o....."] * 4,
            "perc-3": ["................"] * 6 + ["......x.x......."] * 2,
            "bass-2": ["X.......x......."] * 8,
            "bass-1": ["...x.......x...."] * 8,
            "tonal": ["......o.......o."] * 8,
        },
        "keys": [(bar, step, (note,), 2, 92) for bar in range(2, 8) for step, note in zip(range(0, 16, 2), ((62, 65, 69, 72, 69, 65, 64, 62) if bar % 2 == 0 else (60, 64, 67, 69, 67, 64, 62, 57)))],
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
                    add_at(out, sample, step_time(bar, step, tempo, groove["swing"]), VELOCITY[symbol] / 127)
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
