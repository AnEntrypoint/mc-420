import os

import numpy as np

import synth_voices as sv
from audio_dsp import (
    bitcrush, compress, decay_gate, delayed, eq, extend_note, fade_out, hp, load_mono, lp, midi_hz, mix, onset_index,
    repitch, retune, reverb, saturate, seconds, sp1200, transient_boost,
)

LAYOUT = (
    "kick", "cross-stick", "snare", "snare-2", "ghost-snare", "tom-low", "hat-closed", "tom-mid", "hat-pedal", "tom-high",
    "hat-open", "kick-2", "crash", "ride", "rimshot", "ride-bell", "snare-3", "hat-half", "shaker", "perc-1",
    "perc-2", "perc-3", "bass-1", "bass-2", "tonal",
)

LAYOUT_USE = {
    "kick": "main kick (the cajon bass tone in the percussive kit)",
    "cross-stick": "cross-stick, or the kit's click: woodblock or claves",
    "snare": "main backbeat snare (the cajon slap in the percussive kit)",
    "snare-2": "second backbeat voice: a second snare or stick drum beside the main one",
    "ghost-snare": "soft snare stroke for ghost notes",
    "tom-low": "low tom or low hand drum",
    "hat-closed": "closed hi-hat (egg shaker in the percussive kit)",
    "tom-mid": "mid tom or mid hand drum",
    "hat-pedal": "hi-hat foot chick or the shortest hat",
    "tom-high": "high tom or high hand drum",
    "hat-open": "open hi-hat",
    "kick-2": "second kick: a longer, rounder or deeper bass drum",
    "crash": "crash cymbal (gong in the percussive kit)",
    "ride": "ride cymbal bow (low agogo in the percussive kit)",
    "rimshot": "rimshot or rim-stroke accent",
    "ride-bell": "ride bell (high agogo in the percussive kit)",
    "snare-3": "flam, brush sweep or other alternate snare stroke",
    "hat-half": "half-open hi-hat or a short scrape",
    "shaker": "shaker or maracas",
    "perc-1": "percussion: hand drum, conga or tambourine",
    "perc-2": "percussion: tuned log drum, tambourine or wood",
    "perc-3": "percussion: clave, cabasa, triangle or another colour",
    "bass-1": "bass note on the kit's root (a tuned hang note in the percussive kit)",
    "bass-2": "bass note on the fifth",
    "tonal": "one chord voicing or a third tuned note",
}

MADE = "made"


class Slot:
    def __init__(self, name, audio, sound, sources=(MADE,), max_s=None, onset_db=-36.0, floor_db=None, fade_s=None, pitch=None, level=None):
        self.name = name
        self.audio = np.asarray(audio, dtype="float64")
        self.sound = sound
        self.sources = tuple(sources)
        self.max_s = max_s
        self.onset_db = onset_db
        self.floor_db = floor_db
        self.fade_s = fade_s
        self.pitch = pitch
        self.level = level


class KitDesign:
    def __init__(self, name, title, tempo_bpm, key, slots, keys, keys_root_note, keys_sound, keys_sources, keys_max_s=5.0):
        self.name = name
        self.title = title
        self.tempo_bpm = tempo_bpm
        self.key = key
        self.slots = slots
        self.keys = keys
        self.keys_root_note = keys_root_note
        self.keys_sound = keys_sound
        self.keys_sources = tuple(keys_sources)
        self.keys_max_s = keys_max_s


class SourceLibrary:
    def __init__(self, manifest, root):
        self.manifest = manifest
        self.root = root

    def load(self, source_id):
        entry = self.manifest[source_id]
        return load_mono(os.path.join(self.root, source_id, os.path.basename(entry["path"])))

    def hit(self, source_id, onset_db=-40.0, lead_s=0.0):
        x = self.load(source_id)
        x = x[max(0, onset_index(x, onset_db) - seconds(lead_s)):]
        return x / (np.max(np.abs(x)) + 1e-12)

    def mics(self, *layers):
        hits = [(self.hit(source_id), gain) for source_id, gain in layers]
        return normalized(stack(*hits))


def normalized(x):
    return x / (np.max(np.abs(x)) + 1e-12)


def align_to(reference, other, max_lag_s=0.004, window_s=0.04):
    window = seconds(window_s)
    max_lag = seconds(max_lag_s)
    head = np.pad(reference, (0, max(0, window - len(reference))))[:window]
    padded = np.concatenate([np.zeros(max_lag), other, np.zeros(window + max_lag)])
    best_lag, best = 0, 0.0
    for lag in range(-max_lag, max_lag + 1):
        corr = float(np.dot(head, padded[max_lag + lag: max_lag + lag + window]))
        if abs(corr) > abs(best):
            best, best_lag = corr, lag
    shifted = other[best_lag:] if best_lag >= 0 else np.concatenate([np.zeros(-best_lag), other])
    return shifted if best >= 0 else -shifted


def stack(*layers):
    reference = layers[0][0]
    return mix((reference, layers[0][1]), *[(align_to(reference, x), gain) for x, gain in layers[1:]])


def flam(x, grace_s=0.021, grace_gain=0.45, grace_lp_hz=5000.0):
    return mix((lp(x, grace_lp_hz, 1), grace_gain), (delayed(x, grace_s), 1.0))


def chord(*notes):
    return normalized(mix(*[(delayed(repitch(audio, semitones), delay_s), gain) for audio, semitones, delay_s, gain in notes]))


def warm(x, lp_hz=9000.0, drive=1.25, low_cut_hz=30.0):
    y = saturate(normalized(x), drive, 0.02)
    y = eq(y, ("lowshelf", 180.0, 1.5, 0.7), ("highshelf", 6000.0, -1.5, 0.7))
    return hp(lp(y, lp_hz, 2), low_cut_hz, 2)


def break_chain(x, drive=1.5, grit=0.45, glue_db=-14.0, lp_hz=None, low_cut_hz=30.0):
    y = compress(normalized(x), glue_db, 3.0, 0.004, 0.09)
    y = saturate(normalized(y), drive, 0.02)
    y = sp1200(y, grit)
    if lp_hz:
        y = lp(y, lp_hz, 2)
    return hp(y, low_cut_hz, 2)


def machine_cymbal(x, bits=9, wet=0.35, low_cut_hz=400.0):
    y = hp(normalized(x), low_cut_hz, 2)
    y = bitcrush(y, bits, 32000.0, wet)
    return eq(y, ("highshelf", 9000.0, 7.0, 0.7), ("peak", 1000.0, -4.0, 0.8))


def tight(x, hold_s, decay_s):
    return decay_gate(normalized(x), hold_s, decay_s)


def organic(x, room_wet=0.06, low_cut_hz=35.0, seed=31):
    y = hp(normalized(x), low_cut_hz, 2)
    y = compress(y, -16.0, 2.0, 0.004, 0.09)
    return reverb(y, 0.35, 0.003, room_wet, 300.0, 9000.0, seed)


def reshape_envelope(x, hold_s, decay_s, smooth_s=0.004, floor_db=-40.0):
    width = max(1, seconds(smooth_s))
    level = np.convolve(np.abs(x), np.ones(width) / width, mode="same")
    level = np.maximum(level, np.max(level) * 10 ** (floor_db / 20))
    flat = x / level
    return decay_gate(flat / np.max(np.abs(flat)), hold_s, decay_s)


def machine_hat(x, hold_s, decay_s, low_cut_hz=3000.0, bits=6, wet=0.45):
    y = bitcrush(hp(normalized(x), low_cut_hz, 4), bits, 32000.0, wet)
    return reshape_envelope(eq(y, ("highshelf", 8000.0, 5.0, 0.7)), hold_s, decay_s)


def build_edm(library):
    s = {}
    snare = reverb(lp(sv.drum_machine_snare(0.5, 190.0, 0.08, 0.085, 0.72, 0.95, seed=102), 11000.0, 2), 0.25, 0.004, 0.06, seed=102)
    s[0] = Slot("kick", sv.drum_machine_kick(0.6, midi_hz(33), 0.12, 150.0, 0.037, 0.35, 0.03, 1.9, seed=101), "909-style kick: sine-triangle oscillator falling from 205 Hz to A1 (55 Hz) over 40 ms with a noise click, medium decay; pitch curve and click matched to a TR-909 recording", pitch="A1")
    s[1] = Slot("cross-stick", sv.analog_rim(0.12), "analog rim shot: two bridged-T resonators at 1.67 kHz and 455 Hz")
    s[2] = Slot("snare", snare, "drum-machine snare: triangle tones at 190 and 338 Hz with a pitch blip, band-limited snappy noise decaying over 200 ms, short room")
    s[3] = Slot("snare-2", sv.drum_machine_snare(0.32, 232.0, 0.045, 0.075, 0.86, 0.5, seed=112), "dry drum-machine second snare: higher tone and shorter wire decay than the main snare, no room")
    s[4] = Slot("ghost-snare", lp(sv.drum_machine_snare(0.3, 190.0, 0.05, 0.05, 0.6, 0.6, seed=105), 9000.0, 2), "soft short drum-machine snare for ghost notes")
    for index, note, label, decay in ((5, 45, "A2", 0.24), (7, 48, "C3", 0.2), (9, 52, "E3", 0.17)):
        s[index] = Slot("tom-" + label.lower(), sv.analog_tom(0.7, midi_hz(note), decay, seed=100 + index), "analog tom on " + label + ": sine with a pitch bend and a little pink noise", pitch=label)
    s[6] = Slot("hat-closed", machine_hat(library.hit("brd-hh-cl-cl"), 0.006, 0.028), "909-style closed hat: a real 14-inch closed hi-hat, high-passed and blended with a 6-bit copy, as the 909 stores its cymbals, cut to a TR-909 recording's decay", ("brd-hh-cl-cl",))
    s[8] = Slot("hat-pedal", sv.analog_hat(0.15, 0.016, 0.97, noise_mix=0.08, seed=108), "808-style hat chick: six square oscillators through 3.4 and 7.1 kHz band-passes, very short")
    s[10] = Slot("hat-open", machine_hat(library.hit("brd-hh-open-cl"), 0.025, 0.09), "909-style open hat: a real open hi-hat, high-passed, 6-bit blend, cut to the 909's two-stage decay", ("brd-hh-open-cl",))
    s[17] = Slot("hat-half", machine_hat(library.hit("brd-hh-qo-cl"), 0.012, 0.04), "909-style half-open hat from a real quarter-open hi-hat", ("brd-hh-qo-cl",))
    s[11] = Slot("kick-long", sv.analog_bass_drum(1.0, midi_hz(33), 0.16, 0.8, 0.018, drive=1.6), "808-style bass drum: bridged-T sine on A1 with the 808's pitch drop (from about 80 Hz over 40 ms) and its long decay, matched to a TR-808 recording", pitch="A1")
    s[12] = Slot("crash", machine_cymbal(library.mics(("brd-crash-cl", 1.0), ("brd-crash-oh", 0.7))), "17-inch Sabian AAX crash (close and overhead), high-passed with a light 9-bit blend in the manner of sampled drum-machine cymbals", ("brd-crash-cl", "brd-crash-oh"))
    s[13] = Slot("ride", machine_cymbal(library.mics(("brd-ride-cl", 1.0), ("brd-ride-oh", 0.6))), "22-inch Sabian ride, bow (close and overhead), with a light 9-bit blend", ("brd-ride-cl", "brd-ride-oh"))
    s[14] = Slot("rimshot", sv.drum_machine_rim(0.2), "909-style rimshot: resonators at 1.55 and 8.04 kHz over a metallic cluster from 3.8 to 11 kHz, the partials measured from a TR-909 recording")
    s[15] = Slot("ride-bell", machine_cymbal(library.mics(("brd-ride-bell-cl", 1.0), ("brd-ride-bell-oh", 0.6)), 10, 0.25), "22-inch Sabian ride, bell (close and overhead), with a light 10-bit blend", ("brd-ride-bell-cl", "brd-ride-bell-oh"))
    s[16] = Slot("snare-flam", flam(snare, 0.018), "flam of the drum-machine snare: soft grace note 18 ms ahead")
    s[18] = Slot("shaker", organic(library.hit("fp-eggshaker-fast", -14.0, 0.003), 0.03, 300.0), "egg shaker, single forward stroke", ("fp-eggshaker-fast",))
    s[19] = Slot("conga", sv.analog_conga(0.45, midi_hz(64), 0.13), "analog high conga on E4", pitch="E4")
    s[20] = Slot("tambourine", organic(library.hit("vcsl-tamb2-hit"), 0.03, 400.0), "tambourine hit", ("vcsl-tamb2-hit",))
    s[21] = Slot("clave", sv.analog_clave(0.18), "analog clave: bridged-T resonator at 2.48 kHz")
    s[22] = Slot("bass-a1", sv.analog_bass(33, 0.9), "analog mono bass on A1: saw and pulse through a ladder filter with a short envelope, sine sub", pitch="A1")
    s[23] = Slot("bass-e2", sv.analog_bass(40, 0.9), "analog mono bass on E2, the fifth", pitch="E2")
    fm_c4 = library.hit("vcsl-tx-fmpiano-c4-vl2")
    fm_c5 = library.hit("vcsl-tx-fmpiano-c5-vl2")
    am9 = chord((fm_c4, -3, 0.0, 0.9), (fm_c4, 4, 0.004, 0.8), (fm_c5, -5, 0.007, 0.75), (fm_c5, -1, 0.01, 0.7), (fm_c5, 0, 0.012, 0.65))
    s[24] = Slot("chord-am9", hp(am9, 90.0, 2), "Yamaha TX81Z FM electric piano voiced A3 E4 G4 B4 C5 (A minor 9)", ("vcsl-tx-fmpiano-c4-vl2", "vcsl-tx-fmpiano-c5-vl2"), max_s=1.8)
    keys = hp(library.hit("vcsl-tx-fmpiano-c4-vl2"), 50.0, 2)
    return KitDesign("edm", "EDM", 126, "A minor", s, keys, 60, "Yamaha TX81Z FM electric piano, middle C, mid velocity", ("vcsl-tx-fmpiano-c4-vl2",))


def build_psytrance(library):
    s = {}
    kick = sv.kick(0.45, 1500.0, 210.0, midi_hz(30), 0.0018, 0.022, 0.03, 0.085, click=0.45, drive=4.2, seed=201)
    snare = transient_boost(tight(library.mics(("fs-20m_tight-top", 1.0), ("fs-20m_tight-oh", 0.6)), 0.06, 0.06), 4.0)
    s[0] = Slot("kick", eq(kick, ("peak", 100.0, 2.0, 1.2), ("peak", 2500.0, 2.0, 1.0)), "tight kick tuned to F#1 (46 Hz): fast sine sweep from 1.5 kHz, hard click, short tail", pitch="F#1")
    s[1] = Slot("woodblock", organic(library.hit("vcsl-woodblock-click3", -20.0, 0.001), 0.03, 200.0), "woodblock click in place of a cross-stick", ("vcsl-woodblock-click3",))
    s[2] = Slot("snare", snare, "20x12 alder snare struck over tightly sprung microsnare wires (top and overhead), gated short with the attack lifted", ("fs-20m_tight-top", "fs-20m_tight-oh"))
    s[3] = Slot("snare-2", tight(sv.drum_machine_snare(0.26, 228.0, 0.04, 0.055, 0.9, 0.45, seed=203), 0.05, 0.07), "tight dry drum-machine second snare: higher and shorter than the alder snare, for off-beat answers")
    s[4] = Slot("ghost-snare", tight(library.mics(("fs-20m_tight-top-low", 1.0), ("fs-20m_tight-oh-low", 0.6)), 0.04, 0.05), "the same alder snare played softly", ("fs-20m_tight-top-low", "fs-20m_tight-oh-low"))
    s[5] = Slot("frame-drum", tight(retune(library.hit("vcsl-framedrum-l-hit"), midi_hz(42), 96.0, 0.03, 0.3), 0.08, 0.12), "large frame drum tuned to F#2", ("vcsl-framedrum-l-hit",), pitch="F#2")
    s[7] = Slot("darbuka-doum", tight(retune(library.hit("vcsl-darbuka1"), midi_hz(49), 145.0, 0.02, 0.25), 0.06, 0.1), "darbuka doum tuned to C#3", ("vcsl-darbuka1",), pitch="C#3")
    s[9] = Slot("bongo", organic(library.hit("vcsl-bongo-l"), 0.04), "low bongo open hit", ("vcsl-bongo-l",))
    s[6] = Slot("hat-closed", hp(library.hit("un-hh-tight_tip"), 400.0, 2), "14-inch hi-hat, tight, stick tip", ("un-hh-tight_tip",))
    s[8] = Slot("hat-pedal", hp(library.hit("brd-hh-chik-cl"), 350.0, 2), "hi-hat foot chick (close mic)", ("brd-hh-chik-cl",))
    s[10] = Slot("hat-open", tight(hp(library.hit("un-hh-open_tip"), 350.0, 2), 0.12, 0.12), "open hi-hat choked short for off-beats", ("un-hh-open_tip",))
    s[17] = Slot("hat-half", hp(library.hit("un-hh-quarter_tip"), 350.0, 2), "quarter-open hi-hat", ("un-hh-quarter_tip",))
    deep = sv.kick(0.6, 1200.0, 180.0, midi_hz(30), 0.002, 0.03, 0.05, 0.16, click=0.35, drive=3.2, seed=211, tail_s=0.22)
    s[11] = Slot("kick-deep", deep, "longer, deeper kick on F#1 for breakdowns", pitch="F#1")
    s[12] = Slot("crash", library.mics(("un-crash-bow", 1.0), ("un-crash-oh", 0.6)), "16-inch crash bow (close and overhead)", ("un-crash-bow", "un-crash-oh"))
    s[13] = Slot("ride", hp(library.hit("un-ride-bow"), 250.0, 2), "20-inch ride bow", ("un-ride-bow",))
    s[14] = Slot("darbuka-tak", organic(library.hit("fp-darbuka-tak"), 0.04, 120.0), "darbuka tak (rim stroke)", ("fp-darbuka-tak",))
    s[15] = Slot("ride-bell", hp(library.hit("un-ride-bell"), 250.0, 2), "20-inch ride bell", ("un-ride-bell",))
    s[16] = Slot("snare-flam", flam(snare, 0.018, 0.4), "flam of the alder snare: soft grace note 18 ms ahead", ("fs-20m_tight-top", "fs-20m_tight-oh"))
    s[18] = Slot("shaker", tight(hp(library.hit("vcsl-shaker-large-hit", -20.0, 0.002), 300.0, 2), 0.05, 0.05), "large shaker, single hit", ("vcsl-shaker-large-hit",))
    s[19] = Slot("darbouka-tek", organic(library.hit("sw-darbouka-hi"), 0.04, 150.0), "high darbuka tek", ("sw-darbouka-hi",))
    s[20] = Slot("log-drum", retune(library.hit("vcsl-slit-hi"), midi_hz(54), 157.0, 0.03, 0.3), "slit log drum tuned to F#3", ("vcsl-slit-hi",), pitch="F#3")
    s[21] = Slot("cabasa", hp(library.hit("vcsl-cabasa-hit"), 500.0, 2), "cabasa hit", ("vcsl-cabasa-hit",))
    s[22] = Slot("bass-fs1", sv.tight_bass(30, 0.22), "tight rolling bass on F#1: saw through a ladder filter with a fast envelope, sine sub", pitch="F#1")
    s[23] = Slot("bass-cs2", sv.tight_bass(37, 0.22), "tight bass on C#2, the fifth", pitch="C#2")
    s[24] = Slot("bass-fs2", sv.tight_bass(42, 0.22, 2600.0), "tight bass on F#2, the octave", pitch="F#2", level=("kick", -3.0))
    keys = sv.analog_pad(60, 5.2)
    return KitDesign("psytrance", "Psytrance", 145, "F# minor", s, keys, 60, "warm analog-style pad: three drifting saws and a slow-PWM pulse through a soft low-pass, chorus, small hall (C4)", (MADE,))


def build_lofi(library):
    s = {}
    s[0] = Slot("kick", warm(library.mics(("brd-kick-cl-mid", 1.0), ("brd-kick-oh-mid", 0.6)), 7000.0), "24x18 birch kick at medium velocity (close and overhead), warmed", ("brd-kick-cl-mid", "brd-kick-oh-mid"))
    s[1] = Slot("cross-stick", warm(library.mics(("brd-sn-sidestick-top-hi", 1.0), ("brd-sn-sidestick-oh-hi", 0.7))), "cross-stick on the 14-inch snare (top and overhead)", ("brd-sn-sidestick-top-hi", "brd-sn-sidestick-oh-hi"))
    s[2] = Slot("snare-brush", warm(library.mics(("brd-sn-brush-top-max", 1.0), ("brd-sn-brush-oh-max", 0.9))), "brush slap on a 14x8 wooden snare (top and overhead)", ("brd-sn-brush-top-max", "brd-sn-brush-oh-max"))
    s[3] = Slot("snare-stick", warm(library.mics(("brd-sn-center-top-low", 1.0), ("brd-sn-center-oh-low", 0.8))), "soft stick hit in the centre of the same snare", ("brd-sn-center-top-low", "brd-sn-center-oh-low"))
    s[4] = Slot("ghost-brush", warm(library.mics(("brd-sn-brush-top-low", 1.0), ("brd-sn-brush-oh-low", 0.9))), "soft brush tap for ghost notes", ("brd-sn-brush-top-low", "brd-sn-brush-oh-low"))
    for index, tom, label in ((5, "22", "floor"), (7, "15", "mid"), (9, "14", "high")):
        s[index] = Slot("tom-" + label + "-brush", warm(library.mics(("brd-t{}-brush-cl".format(tom), 1.0), ("brd-t{}-brush-oh".format(tom), 0.6))), "{}-inch tom played with brushes".format(tom), ("brd-t{}-brush-cl".format(tom), "brd-t{}-brush-oh".format(tom)))
    s[6] = Slot("hat-closed", warm(library.mics(("brd-hh-tc-cl", 1.0), ("brd-hh-tc-oh", 0.7)), 12000.0, 1.1, 200.0), "14-inch hi-hat, tight closed, stick", ("brd-hh-tc-cl", "brd-hh-tc-oh"))
    s[8] = Slot("hat-pedal", warm(library.mics(("brd-hh-chik-cl", 1.0), ("brd-hh-chik-oh", 0.5)), 12000.0, 1.1, 200.0), "hi-hat foot chick", ("brd-hh-chik-cl", "brd-hh-chik-oh"))
    s[10] = Slot("hat-open-brush", warm(library.mics(("brd-hh-open_brush-cl-max", 1.0), ("brd-hh-open_brush-oh-max", 0.7)), 12000.0, 1.1, 200.0), "open hi-hat struck with a brush", ("brd-hh-open_brush-cl-max", "brd-hh-open_brush-oh-max"))
    s[17] = Slot("hat-half-brush", warm(library.mics(("brd-hh-qo_brush-cl-max", 1.0), ("brd-hh-qo_brush-oh-max", 0.7)), 12000.0, 1.1, 200.0), "quarter-open hi-hat with a brush", ("brd-hh-qo_brush-cl-max", "brd-hh-qo_brush-oh-max"))
    s[11] = Slot("kick-round", warm(library.hit("vd-kickmic-kick"), 6500.0), "second kick, snares off, kick mic, warmed", ("vd-kickmic-kick",))
    s[12] = Slot("crash-brush", warm(library.mics(("brd-crash-brush-cl-max", 1.0), ("brd-crash-brush-oh-max", 0.8)), 11000.0, 1.05, 150.0), "17-inch crash swept with a brush", ("brd-crash-brush-cl-max", "brd-crash-brush-oh-max"))
    s[13] = Slot("ride", warm(library.mics(("brd-ride-cl", 1.0), ("brd-ride-oh", 0.7)), 11000.0, 1.05, 150.0), "22-inch ride bow, stick, medium", ("brd-ride-cl", "brd-ride-oh"))
    s[14] = Slot("rimshot", warm(library.mics(("brd-sn-rimshot-top-low", 1.0), ("brd-sn-rimshot-oh-low", 0.8))), "soft rimshot on the 14-inch snare", ("brd-sn-rimshot-top-low", "brd-sn-rimshot-oh-low"))
    s[15] = Slot("ride-bell", warm(library.mics(("brd-ride-bell-cl", 1.0), ("brd-ride-bell-oh", 0.7)), 11000.0, 1.05, 150.0), "22-inch ride bell", ("brd-ride-bell-cl", "brd-ride-bell-oh"))
    stir = library.mics(("brd-sn-stir-oh", 1.0), ("brd-sn-stir-btm", 0.5))
    s[16] = Slot("brush-sweep", warm(fade_out(stir[seconds(0.15): seconds(1.45)], 0.25), 9000.0, 1.0, 120.0), "circular brush sweep on the snare, one stroke", ("brd-sn-stir-oh", "brd-sn-stir-btm"), onset_db=-30.0, level=("snare", -9.0))
    s[18] = Slot("shaker", organic(library.hit("fp-eggshaker-fast", -14.0, 0.003), 0.04, 300.0), "egg shaker", ("fp-eggshaker-fast",))
    s[19] = Slot("tambourine", warm(library.hit("vcsl-tamb1-hit"), 11000.0, 1.05, 300.0), "tambourine, soft hit", ("vcsl-tamb1-hit",))
    s[20] = Slot("wood-tick", warm(sv.analog_clave(0.24), 9000.0, 1.1, 200.0), "made soft wood tick: a small tuned wood resonator, warmed for the lo-fi kit")
    s[21] = Slot("triangle", hp(library.hit("vcsl-triangle-p", -20.0, 0.002), 600.0, 2), "triangle struck softly, left to ring", ("vcsl-triangle-p",), max_s=2.0, level=("kick", -11.0))
    s[22] = Slot("bass-d2", warm(retune(library.hit("dsm-d2_fa"), midi_hz(38), 74.0, 0.1, 0.6), 4000.0, 1.2, 28.0), "double bass pizzicato D2 (1958 Otto Rubner), warmed", ("dsm-d2_fa",), pitch="D2")
    s[23] = Slot("bass-a2", warm(retune(library.hit("dsm-a2_fa"), midi_hz(45), 110.0, 0.1, 0.6), 4000.0, 1.2, 28.0), "double bass pizzicato A2, the fifth", ("dsm-a2_fa",), pitch="A2")
    wurli = [extend_note(retune(library.hit(source), midi_hz(note), heard, 0.1, 0.6), midi_hz(note), 2.3) for source, note, heard in (("wurli-eb3mp", 53, 156.4), ("wurli-ab3mp", 57, 209.0), ("wurli-db4mp", 60, 277.3), ("wurli-gb4mp", 64, 369.5))]
    dm9 = chord((wurli[0], 0, 0.0, 0.85), (wurli[1], 0, 0.007, 0.8), (wurli[2], 0, 0.013, 0.8), (wurli[3], 0, 0.019, 0.75))
    s[24] = Slot("chord-dm9", warm(dm9, 7000.0, 1.1, 70.0), "Wurlitzer EP200 electric piano at mezzo-piano voiced F3 A3 C4 E4 (rootless D minor 9), each note a real recording tuned to pitch, its sustain continued past the end of the recording by additive resynthesis of its own harmonics at their measured decay rates, softly rolled", ("wurli-eb3mp", "wurli-ab3mp", "wurli-db4mp", "wurli-gb4mp"))
    felt = library.mics(("os-uc-sus-b-c3-vl2", 1.0), ("os-uc-sus-c-c3-vl2", 0.7))
    keys = eq(hp(retune(felt, midi_hz(60), 260.6, 0.1, 0.6), 45.0, 2), ("highshelf", 2500.0, 3.0, 0.7))
    return KitDesign("lofi", "Lo-fi", 82, "D minor", s, keys, 60, "Osiris felt piano: a worn Yamaha C2 grand recorded at half-stick with the soft pedal and sustain pedal down, middle C at the louder of its two soft layers, edge and room mics blended, a little presence added", ("os-uc-sus-b-c3-vl2", "os-uc-sus-c-c3-vl2"))


def build_boombap(library):
    s = {}
    snare = break_chain(library.mics(("fs-14s_basic-top-max", 1.0), ("fs-14s_basic-oh-max", 0.8)), 1.6, 0.5)
    kick = library.mics(("un-k20-clean-out", 1.0), ("un-k20-clean-in", 0.7), ("un-k20-clean-oh", 0.45))
    s[0] = Slot("kick", break_chain(eq(kick, ("peak", 62.0, 3.0, 1.0), ("peak", 3200.0, 2.0, 1.0)), 1.7, 0.5), "20-inch marching bass drum with its microsnare wires off (outside, inside and overhead mics) through compression, drive and a 12-bit 26 kHz sampler stage", ("un-k20-clean-out", "un-k20-clean-in", "un-k20-clean-oh"))
    s[1] = Slot("cross-stick", break_chain(library.mics(("brd-sn-sidestick-top-hi", 1.0), ("brd-sn-sidestick-oh-hi", 0.6)), 1.4, 0.45), "cross-stick, same sampler stage", ("brd-sn-sidestick-top-hi", "brd-sn-sidestick-oh-hi"))
    s[2] = Slot("snare", snare, "14x8 birch snare hit hard (top and overhead) through the sampler stage", ("fs-14s_basic-top-max", "fs-14s_basic-oh-max"))
    s[3] = Slot("snare-2", break_chain(sv.drum_machine_snare(0.36, 205.0, 0.055, 0.10, 0.78, 0.6, seed=312), 1.5, 0.45), "made drum-machine second snare through the same sampler stage as the birch snare, played short for backbeat answers")
    s[4] = Slot("ghost-snare", break_chain(library.mics(("fs-14s_basic-top-low", 1.0), ("fs-14s_basic-oh-low", 0.8)), 1.3, 0.45), "the same birch snare played softly", ("fs-14s_basic-top-low", "fs-14s_basic-oh-low"))
    for index, drum, label in ((5, "tom_floor", "floor"), (7, "tom_mlow", "mid"), (9, "tom_mhi", "high")):
        s[index] = Slot("tom-" + label, break_chain(library.hit("sw-" + drum), 1.4, 0.45), label + " tom through the sampler stage", ("sw-" + drum,))
    s[6] = Slot("hat-closed", break_chain(library.hit("sw-hat_tight"), 1.2, 0.4, low_cut_hz=250.0), "tight closed hi-hat", ("sw-hat_tight",))
    s[8] = Slot("hat-pedal", break_chain(library.hit("sw-hat_foot"), 1.2, 0.4, low_cut_hz=250.0), "hi-hat foot chick", ("sw-hat_foot",))
    s[10] = Slot("hat-open", break_chain(library.hit("sw-hat_open"), 1.2, 0.4, low_cut_hz=250.0), "open hi-hat", ("sw-hat_open",))
    s[17] = Slot("hat-half", break_chain(library.hit("sw-hat_half"), 1.2, 0.4, low_cut_hz=250.0), "half-open hi-hat", ("sw-hat_half",))
    dirty = library.mics(("un-k20-dirty-out", 1.0), ("un-k20-dirty-in", 0.7), ("un-k20-dirty-oh", 0.45))
    s[11] = Slot("kick-buzz", break_chain(eq(dirty, ("peak", 62.0, 2.0, 1.0)), 1.6, 0.5), "the same marching bass drum with one set of microsnare wires on, a buzzier second kick, through the sampler stage", ("un-k20-dirty-out", "un-k20-dirty-in", "un-k20-dirty-oh"))
    s[12] = Slot("crash", break_chain(library.hit("sw-crash"), 1.15, 0.35, low_cut_hz=200.0), "crash cymbal", ("sw-crash",))
    s[13] = Slot("ride", break_chain(library.hit("sw-ride"), 1.15, 0.35, low_cut_hz=200.0), "ride cymbal", ("sw-ride",))
    s[14] = Slot("rimshot", break_chain(library.mics(("fs-13b_rimshot-top", 1.0), ("fs-13b_rimshot-oh", 0.8)), 1.5, 0.5), "13x9 birch snare rimshot (top and overhead)", ("fs-13b_rimshot-top", "fs-13b_rimshot-oh"))
    s[15] = Slot("ride-bell", break_chain(library.hit("un-ride-bell"), 1.15, 0.35, low_cut_hz=200.0), "ride bell", ("un-ride-bell",))
    s[16] = Slot("snare-flam", flam(snare), "flam of the birch snare: soft grace note 21 ms ahead", ("fs-14s_basic-top-max", "fs-14s_basic-oh-max"))
    s[18] = Slot("maracas", break_chain(library.hit("fp-maracas", -15.0, 0.003), 1.1, 0.3, low_cut_hz=300.0), "maracas", ("fp-maracas",))
    s[19] = Slot("tambourine", break_chain(library.hit("fs-tamb"), 1.1, 0.3, low_cut_hz=300.0), "tambourine hit", ("fs-tamb",))
    s[20] = Slot("conga-slap", break_chain(library.hit("vcsl-conga-fm"), 1.3, 0.4), "conga muted slap", ("vcsl-conga-fm",))
    s[21] = Slot("snare-edge", break_chain(library.hit("sw-snare-edge-top"), 1.3, 0.45), "snare struck near the edge, ringing", ("sw-snare-edge-top",))
    s[22] = Slot("bass-c2", warm(retune(library.hit("kbb-bass-c2", -30.0, 0.001), midi_hz(36), 65.4, 0.1, 0.6), 3200.0, 1.4, 30.0), "electric bass (Karoryfer Black and Blue Basses, dark black), fingered forte, C2, warmed", ("kbb-bass-c2",), pitch="C2")
    s[23] = Slot("bass-g2", warm(retune(library.hit("kbb-bass-g2", -30.0, 0.001), midi_hz(43), 98.0, 0.1, 0.6), 3200.0, 1.4, 30.0), "the same electric bass on G2, the fifth", ("kbb-bass-g2",), pitch="G2")
    rhodes_d3 = library.hit("jr-d3-v3")
    rhodes_g3 = library.hit("jr-g3-v3")
    rhodes_b3 = library.hit("jr-b3-v3")
    rhodes_d4 = library.hit("jr-d4-v3")
    cm9 = chord((rhodes_d3, 1, 0.0, 0.85), (rhodes_g3, 0, 0.005, 0.8), (rhodes_b3, -1, 0.009, 0.8), (rhodes_d4, 0, 0.013, 0.75))
    s[24] = Slot("chord-cm9", warm(cm9, 7000.0, 1.2, 80.0), "Rhodes Mark I voiced Eb3 G3 Bb3 D4 (rootless C minor 9)", ("jr-d3-v3", "jr-g3-v3", "jr-b3-v3", "jr-d4-v3"), max_s=2.0)
    keys = warm(repitch(library.hit("jr-b3-v3"), 1.0), 8000.0, 1.15, 40.0)
    return KitDesign("boombap", "Boom bap", 90, "C minor", s, keys, 60, "Rhodes Mark I Stage 73 (jRhodes3d), B3 at medium velocity raised a semitone to C4, lightly warmed", ("jr-b3-v3",))


def build_percussive(library):
    s = {}
    s[0] = Slot("cajon-bass", organic(library.mics(("sw-cajon-rear", 1.0), ("sw-cajon-front", 0.6)), 0.05, 30.0), "cajon bass tone (rear and front mics)", ("sw-cajon-rear", "sw-cajon-front"))
    s[1] = Slot("claves", organic(library.hit("vcsl-claves1"), 0.05, 300.0), "claves", ("vcsl-claves1",))
    s[2] = Slot("cajon-slap", organic(library.hit("fp-cajon-101"), 0.05), "flamenco cajon slap", ("fp-cajon-101",))
    s[3] = Slot("snare-2", organic(sv.drum_machine_snare(0.34, 196.0, 0.05, 0.085, 0.74, 0.55, seed=403), 0.07, 120.0), "made round second snare with a small room, lower and softer than the cajon slap")
    s[4] = Slot("cajon-ghost", organic(library.hit("fp-cajon-217"), 0.05), "flamenco cajon ghost tap", ("fp-cajon-217",))
    s[5] = Slot("frame-drum", tight(retune(library.hit("vcsl-framedrum-l-hit"), midi_hz(45), 96.0, 0.03, 0.3), 0.15, 0.25), "large frame drum tuned to A2", ("vcsl-framedrum-l-hit",), pitch="A2")
    s[7] = Slot("conga", organic(library.hit("vcsl-conga-n"), 0.05), "conga open tone", ("vcsl-conga-n",))
    s[9] = Slot("bongo", organic(library.hit("vcsl-bongo-h"), 0.05), "high bongo open tone", ("vcsl-bongo-h",))
    s[6] = Slot("egg-shaker", hp(library.hit("fp-eggshaker-fast", -14.0, 0.003), 300.0, 2), "egg shaker", ("fp-eggshaker-fast",))
    s[8] = Slot("cabasa", hp(library.hit("vcsl-cabasa-hit"), 400.0, 2), "cabasa hit", ("vcsl-cabasa-hit",))
    s[10] = Slot("tambourine-shake", hp(library.hit("vcsl-tamb2-shake", -8.0, 0.012), 300.0, 2), "tambourine shake", ("vcsl-tamb2-shake",))
    s[17] = Slot("guiro", hp(library.hit("vcsl-guiro-hit"), 200.0, 2), "guiro short scrape", ("vcsl-guiro-hit",))
    s[11] = Slot("djembe", organic(library.hit("sw-djembe-hi"), 0.05, 35.0), "djembe bass and tone", ("sw-djembe-hi",))
    s[12] = Slot("gong", hp(library.hit("vcsl-gong1-2-mp"), 45.0, 2), "gong, medium-soft stroke", ("vcsl-gong1-2-mp",), max_s=2.0)
    s[13] = Slot("agogo-low", hp(library.hit("vcsl-agogo-low"), 200.0, 2), "agogo bell, low", ("vcsl-agogo-low",))
    s[14] = Slot("darbuka-tak", organic(library.hit("fp-darbuka-tak"), 0.05, 120.0), "darbuka tak", ("fp-darbuka-tak",))
    s[15] = Slot("agogo-high", hp(library.hit("vcsl-agogo-high"), 250.0, 2), "agogo bell, high", ("vcsl-agogo-high",))
    s[16] = Slot("darbuka-slap", organic(library.hit("fp-darbuka-pa"), 0.05, 120.0), "darbuka slap", ("fp-darbuka-pa",))
    s[18] = Slot("maracas", hp(library.hit("fp-maracas", -15.0, 0.003), 300.0, 2), "maracas", ("fp-maracas",))
    s[19] = Slot("log-drum", retune(library.hit("vcsl-slit-hi"), midi_hz(50), 157.0, 0.03, 0.3), "slit log drum tuned to D3", ("vcsl-slit-hi",), pitch="D3")
    s[20] = Slot("woodblock", hp(library.hit("vcsl-woodblock-f", -20.0, 0.001), 150.0, 2), "woodblock", ("vcsl-woodblock-f",))
    s[21] = Slot("castanets", hp(library.hit("fp-castanets"), 300.0, 2), "castanets", ("fp-castanets",))
    s[22] = Slot("hang-a3", retune(library.hit("hang-a3"), midi_hz(57), 224.0, 0.15, 0.8), "hang (D minor), A3 tone field", ("hang-a3",), pitch="A3", level=("kick", -6.0))
    s[23] = Slot("hang-d4", retune(library.hit("hang-d4"), midi_hz(62), 297.0, 0.15, 0.8), "hang (D minor), D4 tone field", ("hang-d4",), pitch="D4", level=("kick", -6.0))
    s[24] = Slot("hang-f4", retune(library.hit("hang-f4"), midi_hz(65), 350.0, 0.15, 0.8), "hang (D minor), F4 tone field", ("hang-f4",), pitch="F4", level=("kick", -6.0), max_s=2.0)
    keys = hp(retune(library.hit("vcsl-kalimba-tz-cs3", -20.0, 0.001), midi_hz(60), 271.0, 0.1, 0.6), 60.0, 2)
    return KitDesign("percussive", "Percussive", 110, "D minor", s, keys, 60, "Tanzanian kalimba (mbira), one plucked tine retuned to middle C", ("vcsl-kalimba-tz-cs3",))


KIT_BUILDERS = (
    ("edm", build_edm),
    ("psytrance", build_psytrance),
    ("lofi", build_lofi),
    ("boombap", build_boombap),
    ("percussive", build_percussive),
)
