import json
import os
import sys

import numpy as np
import soundfile as sf

SR = 48000
DRUM_MAX_SAMPLES = 2 * SR
CHROMATIC_MAX_SAMPLES = 5 * SR
NUM_DRUM = 25
BASE_NOTE = 48
LEAD_WINDOW = 48
LEAD_FLOOR_DBFS = -50.0
TAIL_SAMPLES = 16
TAIL_CEILING = 64
SIZE_TARGET_BYTES = 12_000_000
HEADROOM_CEILING = 1.0
HEADROOM_GROUPS = (("kick", "kick-2"), ("snare", "snare-2", "rimshot", "snare-3"), ("bass-1", "bass-2"))
HEADROOM_OFFSETS = (0, 192, 576, 1200)


def check_file(path, max_samples):
    problems = []
    info = sf.info(path)
    if info.samplerate != SR or info.channels != 1 or info.subtype != "PCM_16":
        problems.append("format {} Hz {} ch {}".format(info.samplerate, info.channels, info.subtype))
    data, _ = sf.read(path, dtype="int16")
    if len(data) > max_samples:
        problems.append("length {} samples".format(len(data)))
    if len(data) == 0:
        return problems + ["empty"], 0.0
    lead_peak = np.max(np.abs(data[:LEAD_WINDOW].astype(np.int32)))
    if 20 * np.log10(lead_peak / 32768 + 1e-12) < LEAD_FLOOR_DBFS:
        problems.append("leading silence: first {} samples peak {}".format(LEAD_WINDOW, lead_peak))
    tail_peak = np.max(np.abs(data[-TAIL_SAMPLES:].astype(np.int32)))
    if tail_peak > TAIL_CEILING:
        problems.append("tail not faded: last {} samples peak {}".format(TAIL_SAMPLES, tail_peak))
    if np.max(np.abs(data.astype(np.int32))) >= 32767:
        problems.append("full-scale sample")
    return problems, 20 * np.log10(np.max(np.abs(data.astype(np.int32))) / 32768 + 1e-12)


def headroom_peak(kit_dir, kit):
    groups = []
    for roles in HEADROOM_GROUPS:
        groups.append([sf.read(os.path.join(kit_dir, entry["file"]), dtype="float64")[0] * entry["gain"] for entry in kit["slots"].values() if entry["role"] in roles])
    worst = 0.0
    length = max(len(audio) for group in groups for audio in group) + 2 * max(HEADROOM_OFFSETS)
    for kick in groups[0]:
        for snare in groups[1]:
            for bass in groups[2]:
                for snare_offset in HEADROOM_OFFSETS:
                    for bass_offset in HEADROOM_OFFSETS:
                        total = np.zeros(length)
                        total[: len(kick)] += kick
                        total[snare_offset: snare_offset + len(snare)] += snare
                        total[bass_offset: bass_offset + len(bass)] += bass
                        worst = max(worst, float(np.max(np.abs(total))))
    return worst


def main(assets_root):
    failures = []
    total = 0
    kits = sorted(name for name in os.listdir(assets_root) if os.path.isfile(os.path.join(assets_root, name, "kit.json")))
    for name in kits:
        kit_dir = os.path.join(assets_root, name)
        with open(os.path.join(kit_dir, "kit.json")) as handle:
            kit = json.load(handle)
        if any("coded" in entry for entry in kit.get("slots", {}).values()):
            continue
        listed = set()
        for index, entry in kit["slots"].items():
            if not 0 <= int(index) < NUM_DRUM or entry["note"] != BASE_NOTE + int(index):
                failures.append("{} slot {} note {}".format(name, index, entry["note"]))
            problems, _ = check_file(os.path.join(kit_dir, entry["file"]), DRUM_MAX_SAMPLES)
            failures += ["{}/{}: {}".format(name, entry["file"], p) for p in problems]
            listed.add(entry["file"])
        problems, _ = check_file(os.path.join(kit_dir, kit["keys"]["file"]), CHROMATIC_MAX_SAMPLES)
        failures += ["{}/{}: {}".format(name, kit["keys"]["file"], p) for p in problems]
        listed.add(kit["keys"]["file"])
        stray = sorted(set(f for f in os.listdir(kit_dir) if f.endswith(".wav")) - listed)
        failures += ["{}: unlisted {}".format(name, f) for f in stray]
        size = sum(os.path.getsize(os.path.join(kit_dir, f)) for f in listed)
        total += size
        print("{:11s} {:2d} slots, keys root {}, {:.0f} KB".format(name, len(kit["slots"]), kit["keys"]["root_note"], size / 1024))
        if len(kit["slots"]) != NUM_DRUM:
            failures.append("{} has {} slots".format(name, len(kit["slots"])))
        gains = {entry["gain"] for entry in kit["slots"].values()} | {kit["keys"]["gain"]}
        if len(gains) != 1 or not 0.0 < min(gains) <= 1.0:
            failures.append("{} gains {}".format(name, sorted(gains)))
        worst = headroom_peak(kit_dir, kit)
        print("{:11s} kick + snare + bass at full velocity peak {:.3f} ({:+.1f} dBFS) after gain {}".format(name, worst, 20 * np.log10(worst), kit["keys"]["gain"]))
        if worst >= HEADROOM_CEILING:
            failures.append("{} kick, snare and bass together reach {:.3f} of full scale".format(name, worst))
    print("total {} bytes".format(total))
    if total > SIZE_TARGET_BYTES:
        failures.append("total {} bytes over {}".format(total, SIZE_TARGET_BYTES))
    for failure in failures:
        print("FAIL", failure)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
