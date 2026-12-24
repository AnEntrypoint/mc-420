import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import numpy as np

from audio_dsp import SR, hp, peak_dbfs, peak_loudness, shape_hit, write_wav
from kit_designs import KIT_BUILDERS, LAYOUT, LAYOUT_USE, MADE, SourceLibrary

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
    "kick": 0.5, "cross-stick": 0.25, "snare": 0.5, "snare-2": 0.5, "ghost-snare": 0.3,
    "tom-low": 0.6, "tom-mid": 0.55, "tom-high": 0.5, "hat-closed": 0.2, "hat-pedal": 0.2, "hat-open": 0.9, "hat-half": 0.6,
    "kick-2": 0.6, "crash": 2.0, "ride": 2.0, "rimshot": 0.45, "ride-bell": 1.5, "snare-3": 0.55, "shaker": 0.3,
    "perc-1": 0.6, "perc-2": 0.6, "perc-3": 0.6, "bass-1": 1.4, "bass-2": 1.4, "tonal": 2.0,
}
MAX_DRUM_S = 2.0
SNARE_OVER_KICK_MAX_LU = 1.0

ROLE_LOW_CUT_HZ = {
    "kick": 5.0, "kick-2": 5.0, "bass-1": 5.0, "bass-2": 5.0, "tonal": 5.0,
    "snare": 50.0, "snare-2": 80.0, "ghost-snare": 60.0, "snare-3": 50.0, "rimshot": 50.0, "cross-stick": 100.0,
    "tom-low": 30.0, "tom-mid": 35.0, "tom-high": 40.0,
    "hat-closed": 200.0, "hat-pedal": 200.0, "hat-open": 200.0, "hat-half": 200.0, "shaker": 250.0,
    "crash": 120.0, "ride": 120.0, "ride-bell": 150.0,
    "perc-1": 50.0, "perc-2": 50.0, "perc-3": 50.0,
}

ROLE_LEVEL = {
    "kick": ("peak", KICK_MIN_LUFS), "kick-2": ("kick", 0.0), "snare": ("peak", SNARE_MIN_LUFS),
    "snare-2": ("snare", -1.0), "ghost-snare": ("snare", -11.0), "rimshot": ("snare", 0.0), "snare-3": ("snare", 0.0), "cross-stick": ("snare", -7.0),
    "tom-low": ("snare", -2.0), "tom-mid": ("snare", -2.0), "tom-high": ("snare", -2.0),
    "hat-closed": ("kick", -10.0), "hat-pedal": ("kick", -12.0), "hat-open": ("kick", -8.0), "hat-half": ("kick", -9.0),
    "crash": ("kick", -5.0), "ride": ("kick", -9.0), "ride-bell": ("kick", -9.0), "shaker": ("kick", -13.0),
    "perc-1": ("kick", -8.0), "perc-2": ("kick", -8.0), "perc-3": ("kick", -8.0),
    "bass-1": ("kick", -2.0), "bass-2": ("kick", -2.0), "tonal": ("kick", -5.0),
}

HEADROOM_CEILING_DBFS = -1.0
HEADROOM_KICK_ROLES = ("kick", "kick-2")
HEADROOM_SNARE_ROLES = ("snare", "snare-2", "rimshot", "snare-3")
HEADROOM_BASS_ROLES = ("bass-1", "bass-2")
HEADROOM_OFFSETS_S = (0.0, 0.004, 0.012, 0.025)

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


def slot_max_s(slot, role):
    return min(slot.max_s or ROLE_MAX_S[role], MAX_DRUM_S)


def shifted(x, offset_s, length):
    out = np.zeros(length)
    start = int(round(offset_s * SR))
    end = min(length, start + len(x))
    out[start:end] = x[: end - start]
    return out


def headroom_gain(levelled):
    def chosen(roles):
        return [audio for index, audio in levelled.items() if LAYOUT[index] in roles]
    worst = 0.0
    length = max(len(audio) for audio in levelled.values()) + int(max(HEADROOM_OFFSETS_S) * SR) * 2
    for kick in chosen(HEADROOM_KICK_ROLES):
        for snare in chosen(HEADROOM_SNARE_ROLES):
            for bass in chosen(HEADROOM_BASS_ROLES):
                for snare_offset in HEADROOM_OFFSETS_S:
                    for bass_offset in HEADROOM_OFFSETS_S:
                        total = shifted(kick, 0.0, length) + shifted(snare, snare_offset, length) + shifted(bass, bass_offset, length)
                        worst = max(worst, float(np.max(np.abs(total))))
    gain = min(1.0, db_to_gain(HEADROOM_CEILING_DBFS) / worst)
    return float(np.floor(gain * 1000) / 1000), worst


def shaped_slots(design):
    shaped = {}
    for index, slot in sorted(design.slots.items()):
        role = LAYOUT[index]
        floor_db = TAIL_FLOOR_DB if slot.floor_db is None else slot.floor_db
        filtered = hp(slot.audio, ROLE_LOW_CUT_HZ[role], 2)
        shaped[index] = shape_hit(filtered, slot_max_s(slot, role), floor_db, slot.onset_db, slot.fade_s)
    return shaped


def slot_level(design, index):
    return design.slots[index].level or ROLE_LEVEL[LAYOUT[index]]


def levelled_slots(design, shaped):
    levelled = {}
    for index, audio in shaped.items():
        reference, value = slot_level(design, index)
        if reference == "peak":
            levelled[index] = peak_role_level(audio, value)
    kick_loudness = peak_loudness(levelled[0])
    snare_excess = peak_loudness(levelled[2]) - (kick_loudness + SNARE_OVER_KICK_MAX_LU)
    if snare_excess > 0:
        levelled[2] = levelled[2] * db_to_gain(-snare_excess)
    references = {"kick": kick_loudness, "snare": peak_loudness(levelled[2])}
    for index, audio in shaped.items():
        reference, offset_db = slot_level(design, index)
        if reference != "peak":
            max_clip = PEAK_ROLE_MAX_CLIP_DB if LAYOUT[index] in ("kick-2", "snare-3", "rimshot") else OTHER_MAX_CLIP_DB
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


def layout_description():
    return [{"note": BASE_NOTE + index, "key": note_name(BASE_NOTE + index), "role": role, "use": LAYOUT_USE[role]} for index, role in enumerate(LAYOUT)]


def build_kit(design, assets_root):
    kit_dir = os.path.join(assets_root, design.name)
    shaped = shaped_slots(design)
    levelled, references = levelled_slots(design, shaped)
    keys_shaped = shape_hit(design.keys, design.keys_max_s, -60.0, -30.0, None, 0.3, 0.05, 0.6)
    keys = fit_level(keys_shaped, references[KEYS_LEVEL[0]] + KEYS_LEVEL[1], KEYS_PEAK_CEILING_DBFS, 0.0)
    gain, worst = headroom_gain(levelled)
    files = {index: slot_file(index, design.slots[index]) for index in levelled}
    clear_kit_dir(kit_dir, set(files.values()) | {KEYS_FILE})
    slots = {}
    for index, audio in sorted(levelled.items()):
        slot = design.slots[index]
        write_wav(os.path.join(kit_dir, files[index]), audio)
        entry = {"file": files[index], "note": BASE_NOTE + index, "key": note_name(BASE_NOTE + index), "role": LAYOUT[index], "gain": gain, "sound": slot.sound, "sources": list(slot.sources)}
        if slot.pitch:
            entry["pitch"] = slot.pitch
        entry.update(describe(audio))
        slots[str(index)] = entry
    write_wav(os.path.join(kit_dir, KEYS_FILE), keys)
    keys_entry = {"file": KEYS_FILE, "root_note": design.keys_root_note, "root_key": note_name(design.keys_root_note), "gain": gain, "sound": design.keys_sound, "sources": list(design.keys_sources)}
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
        "levels": "baked into each file: kicks and snares peak near -1 dBFS and every other slot sits at a loudness offset from them; gain is the linear playback multiplier the sampler applies",
        "headroom": {
            "gain": gain,
            "gain_db": round(20 * np.log10(gain), 2),
            "worst_kick_snare_bass_peak": round(worst, 3),
            "rule": "kick, snare and bass slots struck together at velocity 127 (onsets up to 25 ms apart) sum to at most {} dBFS after gain".format(HEADROOM_CEILING_DBFS),
        },
        "layout": layout_description(),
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


ATTRIBUTION_TITLES = {
    "sfzinstruments/GregSullivan.E-Pianos": "Wurlitzer EP200 samples from Greg Sullivan's E-Pianos",
    "sfzinstruments/jlearman.jRhodes3d": "jRhodes3d, samples of a 1977 Rhodes Mark I Stage 73",
}
REFERENCES = (
    ("808patterns 01.ogg", "https://commons.wikimedia.org/wiki/File:808patterns_01.ogg", "Theofanis Siassios", "CC BY-SA 3.0", "https://creativecommons.org/licenses/by-sa/3.0/", "patterns played on a Roland TR-808; the EDM kick-long was matched to its bass drum's pitch and decay"),
    ("909 house pattern.ogg", "https://commons.wikimedia.org/wiki/File:909_house_pattern.ogg", "Christian Carville", "CC BY-SA 4.0", "https://creativecommons.org/licenses/by-sa/4.0/", "a house pattern played on a Roland TR-909; the EDM kick, clap, rimshot and hats were matched to its pitch curves, envelopes, spectra and partials"),
)
LAYERED_KITS = (
    "## Layered kits",
    "",
    "The kits in folders named `kit-` and a number (LONG KICK, BREATH, TRIPLETS) were synthesised for this project, with no recorded material.",
    "They have 12 drums, each recorded at three strengths and several times, and no keys sample. Their sound names are in each kit.json.",
    "",
)
SHARE_ALIKE = "CC-BY-SA"
ATTRIBUTION = "CC-BY"
CHANGES = "trimmed to the transient, filtered, repitched or retuned, layered into chords, saturated and level-matched as each slot description says"


def files_using(kits, sources):
    return sorted("{}/{}".format(kit["kit"], entry["file"]) for kit in kits for entry in list(kit["slots"].values()) + [kit["keys"]] if set(entry["sources"]) & set(sources))


def attribution_lines(kits, manifest, used):
    by_repo = {}
    for source in used:
        entry = manifest[source]
        if entry["licence"].startswith(ATTRIBUTION):
            by_repo.setdefault(entry["repo"], []).append(source)
    lines = []
    for repo, sources in sorted(by_repo.items()):
        entry = manifest[sources[0]]
        share_alike = entry["licence"].startswith(SHARE_ALIKE)
        lines += [
            "- {} by {} - https://github.com/{} - licensed under {} ({}). Changes: {}.".format(ATTRIBUTION_TITLES.get(repo, repo), entry["author"], repo, entry["licence"], entry["licence_url"], CHANGES),
            "  Used in {}.{}".format(", ".join(files_using(kits, sources)), " These derived files are themselves licensed {}.".format(entry["licence"]) if share_alike else ""),
        ]
    return lines


def credits_markdown(kits, manifest, assets_root):
    used = sorted({source for kit in kits for entry in list(kit["slots"].values()) + [kit["keys"]] for source in entry["sources"] if source != MADE})
    share_alike_used = any(manifest[source]["licence"].startswith(SHARE_ALIKE) for source in used)
    lines = [
        "# Factory kit credits",
        "",
        "Five factory drum kits for MC-420 (aloop). Each kit fills the 25 drum slots (keys C3 to C5, MIDI 48 to 72) and has one chromatic keys sample",
        "recorded at its root note. Every file is 48 kHz, 16-bit, mono, starts on its transient and ends in a fade.",
        "",
        "Licence policy: only sounds made in this repository, CC0 or public-domain recordings, CC BY recordings with the attribution below, or",
        "CC BY-SA recordings, whose derived files then carry CC BY-SA. Nothing non-commercial, no-derivatives, GPL, personal-use-only, or behind an account.",
        "{}".format("Some files below derive from CC BY-SA recordings and are licensed CC BY-SA." if share_alike_used else "No CC BY-SA recording is used, so every file here is CC0 or CC BY as its sources allow."),
        "",
        "## Shared layout",
        "",
        "Every kit uses the same keys for the same jobs, so a player can switch kits without relearning the keyboard. The percussive kit maps",
        "world percussion onto the same jobs (for example the cajon bass is the kick and egg shaker the closed hat); its table below names each sound.",
        "",
        "| Key | MIDI | Role | Use |",
        "|---|---|---|---|",
    ]
    lines += ["| {} | {} | {} | {} |".format(item["key"], item["note"], item["role"], item["use"]) for item in layout_description()]
    lines += [
        "",
        "Slot gains: kick, snare and bass are levelled to hit hard on their own, so each kit.json gives every slot and the keys sample one gain",
        "that keeps a kick, a snare and a bass note struck together at full velocity below {} dBFS.".format(HEADROOM_CEILING_DBFS),
        "",
        "## Attribution required",
        "",
    ]
    lines += attribution_lines(kits, manifest, used) or ["No attribution-licensed recording is used."]
    lines += [
        "",
        "## Made sounds",
        "",
        "Sources marked `made` were synthesised here, with no recorded material: the voice models are in tools/factory-kits/synth_voices.py",
        "(drum-machine circuit models, analog bass and pad, psy kick) and each sound's settings are in tools/factory-kits/kit_designs.py.",
        "",
        *LAYERED_KITS,
        "## Reference recordings",
        "",
        "These recordings were listened to and measured to tune made sounds. No audio from them is in any kit file, so their licences do not pass on.",
        "",
    ]
    lines += ["- [{}]({}) by {}, {} ({}): {}.".format(title, url, author, licence, licence_url, use) for title, url, author, licence, licence_url, use in REFERENCES]
    lines += [""]
    for kit in kits:
        lines += ["## {} ({} BPM, {}) - {:.0f} KB, slot gain {}".format(kit["title"], kit["tempo_bpm"], kit["key"], kit_bytes(assets_root, kit) / 1024, kit["headroom"]["gain"]), "", "| Key | Role | File | Sound | Sources |", "|---|---|---|---|---|"]
        for index in sorted(kit["slots"], key=int):
            entry = kit["slots"][index]
            lines.append("| {} | {} | {} | {} | {} |".format(entry["key"], entry["role"], entry["file"], entry["sound"], ", ".join(entry["sources"])))
        keys = kit["keys"]
        lines.append("| root {} | keys | {} | {} | {} |".format(keys["root_key"], keys["file"], keys["sound"], ", ".join(keys["sources"])))
        lines.append("")
    lines += ["## Sources", "", "| Id | File | Author | Licence | SHA-256 |", "|---|---|---|---|---|"]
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
