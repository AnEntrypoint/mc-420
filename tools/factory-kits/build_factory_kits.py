import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import numpy as np

from audio_dsp import SR, hp, peak_dbfs, peak_loudness, shape_hit, write_wav
from kit_designs import KIT_BUILDERS, LAYOUT, SYNTH, SourceLibrary

BASE_NOTE = 48
KEYS_FILE = "keys.wav"
PEAK_CEILING_DBFS = -1.0
KEYS_PEAK_CEILING_DBFS = -3.0
TAIL_FLOOR_DB = -48.0
KICK_MIN_LUFS = -10.5
SNARE_MIN_LUFS = -10.0
PEAK_ROLE_MAX_CLIP_DB = 8.0
OTHER_MAX_CLIP_DB = 6.0
KNEE = 0.7
NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")

ROLE_MAX_S = {
    "kick": 0.42, "kick-alt": 0.4, "snare": 0.35, "snare-alt": 0.4, "clap": 0.4, "rim": 0.15,
    "tom-low": 0.33, "tom-mid": 0.3, "tom-high": 0.27, "hat-closed": 0.1, "hat-pedal": 0.12, "hat-open": 0.4,
    "crash": 0.8, "ride": 0.5, "shaker": 0.2, "perc-1": 0.28, "perc-2": 0.28, "perc-3": 0.28, "perc-4": 0.28,
    "bass": 0.5, "stab": 0.55, "fx-1": 0.65, "fx-2": 0.6, "riser": 2.0, "impact": 0.9,
}
SNARE_OVER_KICK_MAX_LU = 1.0

ROLE_LOW_CUT_HZ = {
    "kick": 5.0, "kick-alt": 5.0, "bass": 5.0, "impact": 5.0, "riser": 40.0,
    "snare": 60.0, "snare-alt": 60.0, "clap": 120.0, "rim": 120.0,
    "tom-low": 35.0, "tom-mid": 40.0, "tom-high": 45.0,
    "hat-closed": 250.0, "hat-pedal": 250.0, "hat-open": 250.0, "shaker": 300.0,
    "crash": 150.0, "ride": 150.0,
    "perc-1": 60.0, "perc-2": 60.0, "perc-3": 60.0, "perc-4": 60.0,
    "stab": 50.0, "fx-1": 40.0, "fx-2": 40.0,
}

ROLE_LEVEL = {
    "kick": ("peak", KICK_MIN_LUFS), "kick-alt": ("kick", 0.0), "snare": ("peak", SNARE_MIN_LUFS), "snare-alt": ("snare", 0.0),
    "clap": ("snare", -1.0), "rim": ("snare", -6.0),
    "tom-low": ("snare", -2.0), "tom-mid": ("snare", -2.0), "tom-high": ("snare", -2.0),
    "hat-closed": ("kick", -10.0), "hat-pedal": ("kick", -12.0), "hat-open": ("kick", -8.0),
    "crash": ("kick", -6.0), "ride": ("kick", -9.0), "shaker": ("kick", -12.0),
    "perc-1": ("kick", -6.0), "perc-2": ("kick", -6.0), "perc-3": ("kick", -6.0), "perc-4": ("kick", -6.0),
    "bass": ("kick", -1.0), "stab": ("kick", -4.0), "fx-1": ("kick", -7.0), "fx-2": ("kick", -6.0),
    "riser": ("kick", -5.0), "impact": ("kick", 0.0),
}

KEYS_LEVEL = ("kick", -8.0)


def note_name(note):
    return "{}{}".format(NOTE_NAMES[note % 12], note // 12 - 1)


def db_to_gain(db):
    return 10 ** (db / 20)


def knee_clip(x, ceiling, knee=KNEE):
    threshold = knee * ceiling
    magnitude = np.abs(x)
    over = magnitude > threshold
    out = x.copy()
    out[over] = np.sign(x[over]) * (ceiling - (ceiling - threshold) * np.exp(-(magnitude[over] - threshold) / (ceiling - threshold)))
    return out


def fit_level(x, target_lufs, ceiling_dbfs, max_clip_db):
    ceiling = db_to_gain(ceiling_dbfs)
    linear = x * db_to_gain(target_lufs - peak_loudness(x))
    if np.max(np.abs(linear)) <= KNEE * ceiling:
        return linear
    at_knee = x * (KNEE * ceiling / np.max(np.abs(x)))
    low, high = 0.0, max_clip_db - 20 * np.log10(KNEE)
    if peak_loudness(knee_clip(at_knee * db_to_gain(high), ceiling)) <= target_lufs:
        return knee_clip(at_knee * db_to_gain(high), ceiling)
    for _ in range(24):
        middle = 0.5 * (low + high)
        if peak_loudness(knee_clip(at_knee * db_to_gain(middle), ceiling)) < target_lufs:
            low = middle
        else:
            high = middle
    return knee_clip(at_knee * db_to_gain(high), ceiling)


def peak_role_level(x, min_lufs):
    at_peak = x * db_to_gain(PEAK_CEILING_DBFS - peak_dbfs(x))
    if peak_loudness(at_peak) >= min_lufs:
        return at_peak
    return fit_level(x, min_lufs, PEAK_CEILING_DBFS, PEAK_ROLE_MAX_CLIP_DB)


def slot_max_s(design, slot, role):
    cap = min(slot.max_s or ROLE_MAX_S[role], ROLE_MAX_S[role])
    return cap if role == "riser" else cap * design.tail_scale


def shaped_slots(design):
    shaped = {}
    for index, slot in sorted(design.slots.items()):
        role = LAYOUT[index]
        floor_db = TAIL_FLOOR_DB if slot.floor_db is None else slot.floor_db
        filtered = hp(slot.audio, ROLE_LOW_CUT_HZ[role], 2)
        shaped[index] = shape_hit(filtered, slot_max_s(design, slot, role), floor_db, slot.onset_db, slot.fade_s)
    return shaped


def levelled_slots(shaped):
    levelled = {}
    for index, audio in shaped.items():
        reference, value = ROLE_LEVEL[LAYOUT[index]]
        if reference == "peak":
            levelled[index] = peak_role_level(audio, value)
    kick_loudness = peak_loudness(levelled[0])
    snare_excess = peak_loudness(levelled[2]) - (kick_loudness + SNARE_OVER_KICK_MAX_LU)
    if snare_excess > 0:
        levelled[2] = levelled[2] * db_to_gain(-snare_excess)
    references = {"kick": kick_loudness, "snare": peak_loudness(levelled[2])}
    for index, audio in shaped.items():
        reference, offset_db = ROLE_LEVEL[LAYOUT[index]]
        if reference != "peak":
            max_clip = PEAK_ROLE_MAX_CLIP_DB if LAYOUT[index] in ("kick-alt", "snare-alt") else OTHER_MAX_CLIP_DB
            levelled[index] = fit_level(audio, references[reference] + offset_db, PEAK_CEILING_DBFS, max_clip)
    return levelled, references


def slot_file(index, slot):
    return "{:02d}-{}.wav".format(index, slot.name)


def describe(audio):
    return {
        "seconds": round(len(audio) / SR, 3),
        "peak_dbfs": round(peak_dbfs(audio), 2),
        "loudness_lufs": round(peak_loudness(audio), 2),
    }


def clear_kit_dir(kit_dir, keep):
    os.makedirs(kit_dir, exist_ok=True)
    for name in os.listdir(kit_dir):
        if name.endswith(".wav") and name not in keep:
            os.remove(os.path.join(kit_dir, name))


def build_kit(design, assets_root):
    kit_dir = os.path.join(assets_root, design.name)
    shaped = shaped_slots(design)
    levelled, references = levelled_slots(shaped)
    keys_shaped = shape_hit(design.keys, design.keys_max_s, -60.0, -30.0, None, 0.3, 0.05, 0.6)
    keys = fit_level(keys_shaped, references[KEYS_LEVEL[0]] + KEYS_LEVEL[1], KEYS_PEAK_CEILING_DBFS, 0.0)
    files = {index: slot_file(index, design.slots[index]) for index in levelled}
    clear_kit_dir(kit_dir, set(files.values()) | {KEYS_FILE})
    slots = {}
    for index, audio in sorted(levelled.items()):
        slot = design.slots[index]
        write_wav(os.path.join(kit_dir, files[index]), audio)
        entry = {"file": files[index], "note": BASE_NOTE + index, "key": note_name(BASE_NOTE + index), "role": LAYOUT[index], "gain": 1.0, "sound": slot.sound, "sources": list(slot.sources)}
        if slot.pitch:
            entry["pitch"] = slot.pitch
        entry.update(describe(audio))
        slots[str(index)] = entry
    write_wav(os.path.join(kit_dir, KEYS_FILE), keys)
    keys_entry = {"file": KEYS_FILE, "root_note": design.keys_root_note, "root_key": note_name(design.keys_root_note), "gain": 1.0, "sound": design.keys_sound, "sources": list(design.keys_sources)}
    keys_entry.update(describe(keys))
    kit = {
        "kit": design.name,
        "title": design.title,
        "tempo_bpm": design.tempo_bpm,
        "key": design.key,
        "sample_rate": SR,
        "bits": 16,
        "channels": 1,
        "base_note": BASE_NOTE,
        "levels": "baked into each file; gain is a linear playback multiplier and 1.0 plays the file as stored",
        "slots": slots,
        "keys": keys_entry,
    }
    with open(os.path.join(kit_dir, "kit.json"), "w") as handle:
        json.dump(kit, handle, indent=2)
        handle.write("\n")
    return kit


def kit_bytes(assets_root, kit):
    names = [entry["file"] for entry in kit["slots"].values()] + [kit["keys"]["file"]]
    return sum(os.path.getsize(os.path.join(assets_root, kit["kit"], name)) for name in names)


def credit_link(entry):
    return "[{}]({})".format(os.path.basename(entry["path"]), entry["url"])


def credits_markdown(kits, manifest, assets_root):
    used = sorted({source for kit in kits for entry in list(kit["slots"].values()) + [kit["keys"]] for source in entry["sources"] if source != SYNTH})
    lines = [
        "# Factory kit credits",
        "",
        "Five factory drum kits for MC-420 (aloop), each with 25 drum slots (keys C3 to C5, MIDI 48 to 72) and one chromatic keys sample.",
        "Every file is 48 kHz, 16-bit, mono. Sounds are either synthesised in this repository by tools/factory-kits (lanmower) or derived from",
        "CC0 or CC BY recordings listed below. Every derived sound is trimmed, filtered, saturated, bit-reduced, layered or repitched as its",
        "slot description says; none is the unmodified source.",
        "",
        "Licence policy: only synthesised sound, CC0 or public-domain recordings, or CC BY recordings with the attribution below.",
        "",
        "## Attribution required (CC BY 4.0)",
        "",
        "Samples based on jRhodes3d by Jeffrey Learman - https://github.com/sfzinstruments/jlearman.jRhodes3d - licensed under CC BY 4.0",
        "(https://creativecommons.org/licenses/by/4.0/). Changes: notes repitched, mixed into a chord, saturated, low-passed, bit-reduced and given wow and flutter.",
        "Used in lofi/keys.wav, lofi/20-rhodes-dm9.wav and lofi/22-tape-stop.wav.",
        "",
    ]
    for kit in kits:
        lines += ["## {} ({} BPM, {}) - {:.0f} KB".format(kit["title"], kit["tempo_bpm"], kit["key"], kit_bytes(assets_root, kit) / 1024), "", "| Key | Slot | File | Sound | Sources |", "|---|---|---|---|---|"]
        for index in sorted(kit["slots"], key=int):
            entry = kit["slots"][index]
            lines.append("| {} | {} | {} | {} | {} |".format(entry["key"], entry["role"], entry["file"], entry["sound"], ", ".join(entry["sources"])))
        keys = kit["keys"]
        lines.append("| root {} | keys | {} | {} | {} |".format(keys["root_key"], keys["file"], keys["sound"], ", ".join(keys["sources"])))
        lines.append("")
    lines += ["## Sources", "", "`synth` means synthesised from scratch by tools/factory-kits/synth_voices.py and kit_designs.py (no recorded material).", "", "| Id | File | Author | Licence | SHA-256 |", "|---|---|---|---|---|"]
    for source in used:
        entry = manifest[source]
        lines.append("| {} | {} | {} | [{}]({}) | {} |".format(source, credit_link(entry), entry["author"], entry["licence"], entry["licence_url"], entry["sha256"][:16]))
    lines += ["", "Rebuild: `python3 -I -B tools/factory-kits/fetch_sources.py tools/factory-kits/sources.json <downloads>`, then `python3 -I -B tools/factory-kits/build_factory_kits.py tools/factory-kits/sources.json <downloads> assets/factory-kits`. Check with `python3 -I -B tools/factory-kits/check_factory_kits.py assets/factory-kits`; render 8-bar demo grooves with `python3 -I -B tools/factory-kits/render_kit_previews.py assets/factory-kits <preview dir>`.", ""]
    return "\n".join(lines), used


def main(manifest_path, downloads_root, assets_root):
    with open(manifest_path) as handle:
        manifest = json.load(handle)
    library = SourceLibrary(manifest, downloads_root)
    kits = [build_kit(builder(library), assets_root) for _, builder in KIT_BUILDERS]
    text, used = credits_markdown(kits, manifest, assets_root)
    with open(os.path.join(assets_root, "CREDITS.md"), "w") as handle:
        handle.write(text)
    unused = sorted(set(manifest) - set(used))
    total = sum(kit_bytes(assets_root, kit) for kit in kits)
    for kit in kits:
        print("{:11s} {:3d} slots {:7.0f} KB".format(kit["kit"], len(kit["slots"]), kit_bytes(assets_root, kit) / 1024))
        for index in sorted(kit["slots"], key=int):
            entry = kit["slots"][index]
            print("   {:>3s} {:24s} {:5.2f}s peak {:6.2f} loud {:6.2f}".format(entry["key"], entry["file"], entry["seconds"], entry["peak_dbfs"], entry["loudness_lufs"]))
        keys = kit["keys"]
        print("   key {:24s} {:5.2f}s peak {:6.2f} loud {:6.2f}".format(keys["file"], keys["seconds"], keys["peak_dbfs"], keys["loudness_lufs"]))
    print("total {:.2f} MB, unused sources: {}".format(total / 1e6, ", ".join(unused) or "none"))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3])
