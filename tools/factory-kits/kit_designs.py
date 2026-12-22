import os

import numpy as np

import synth_voices as sv
from audio_dsp import (
    SR, biquad, bitcrush, compress, delayed, env_attack_decay, env_exp, eq, fade_in, fade_out, hp, load_mono,
    lp, midi_hz, mix, noise, onset_index, pad_to, repitch, reverb, reverse, saturate, seconds, sp1200,
    swept_svf, tail_index, time_axis, transient_boost, varispeed, vinyl_crackle, wow_flutter,
)

LAYOUT = (
    "kick", "rim", "snare", "clap", "snare-alt", "tom-low", "hat-closed", "tom-mid", "hat-pedal", "tom-high",
    "hat-open", "kick-alt", "crash", "ride", "shaker", "perc-1", "perc-2", "perc-3", "perc-4", "bass", "stab",
    "fx-1", "fx-2", "riser", "impact",
)

SYNTH = "synth"


class Slot:
    def __init__(self, name, audio, sound, sources=(SYNTH,), max_s=None, onset_db=-36.0, floor_db=None, fade_s=None, pitch=None):
        self.name = name
        self.audio = np.asarray(audio, dtype="float64")
        self.sound = sound
        self.sources = tuple(sources)
        self.max_s = max_s
        self.onset_db = onset_db
        self.floor_db = floor_db
        self.fade_s = fade_s
        self.pitch = pitch


class KitDesign:
    def __init__(self, name, title, tempo_bpm, key, slots, keys, keys_root_note, keys_sound, keys_sources, keys_max_s=1.8, tail_scale=1.0):
        self.keys_max_s = keys_max_s
        self.tail_scale = tail_scale
        self.name = name
        self.title = title
        self.tempo_bpm = tempo_bpm
        self.key = key
        self.slots = slots
        self.keys = keys
        self.keys_root_note = keys_root_note
        self.keys_sound = keys_sound
        self.keys_sources = tuple(keys_sources)


class SourceLibrary:
    def __init__(self, manifest, root):
        self.manifest = manifest
        self.root = root

    def load(self, source_id):
        entry = self.manifest[source_id]
        return load_mono(os.path.join(self.root, source_id, os.path.basename(entry["path"])))

    def hit(self, source_id, onset_db=-40.0):
        x = self.load(source_id)
        x = x[onset_index(x, onset_db):]
        return x / (np.max(np.abs(x)) + 1e-12)


def normalized(x):
    return x / (np.max(np.abs(x)) + 1e-12)


def align_to(reference, other, max_lag_s=0.004, window_s=0.04):
    window = seconds(window_s)
    max_lag = seconds(max_lag_s)
    head = pad_to(reference, window)
    padded = np.concatenate([np.zeros(max_lag), pad_to(other, len(other) + max_lag)])
    best_lag, best = 0, 0.0
    for lag in range(-max_lag, max_lag + 1):
        corr = float(np.dot(head, padded[max_lag + lag: max_lag + lag + window]))
        if abs(corr) > abs(best):
            best, best_lag = corr, lag
    shifted = other[best_lag:] if best_lag >= 0 else np.concatenate([np.zeros(-best_lag), other])
    return shifted if best >= 0 else -shifted


def stack(*layers):
    reference = layers[0][0]
    aligned = [(reference, layers[0][1])] + [(align_to(reference, x), gain) for x, gain in layers[1:]]
    return mix(*aligned)


def shorten(x, length_s, fade_s=0.05):
    return fade_out(x[: seconds(length_s)], fade_s)


def lofi_drum(x, lp_hz=7000.0, bits=11, rate=22050.0, crush_wet=0.35, drive=1.5, low_cut_hz=30.0):
    y = saturate(normalized(x), drive, 0.03)
    y = lp(y, lp_hz, 2)
    y = bitcrush(y, bits, rate, crush_wet)
    y = lp(y, min(lp_hz * 1.5, 16000.0), 1)
    return hp(y, low_cut_hz, 2)


def lofi_keys(x, seed=5):
    y = wow_flutter(normalized(x), 0.5, 0.0015, 7.0, 0.0003, seed)
    y = saturate(y, 1.3, 0.02)
    y = biquad(y, "lowshelf", 160.0, 0.7, 1.5)
    y = lp(y, 6200.0, 2)
    return hp(bitcrush(y, 12, 30000.0, 0.15), 40.0, 2)


def boombap_drum(x, drive=1.6, wet=0.85, lp_hz=None, low_cut_hz=28.0):
    y = saturate(normalized(x), drive, 0.02)
    y = sp1200(y, wet)
    if lp_hz:
        y = lp(y, lp_hz, 2)
    return hp(y, low_cut_hz, 2)


def dusty_piano(x):
    y = hp(normalized(x), 70.0, 2)
    y = eq(y, ("peak", 250.0, 2.0, 0.8), ("peak", 3200.0, -1.5, 1.0))
    y = saturate(y, 1.4, 0.02)
    y = sp1200(y, 0.3)
    return lp(y, 9000.0, 2)


def natural_perc(x, room_wet=0.08, drive=1.15, seed=31, low_cut_hz=35.0):
    y = hp(normalized(x), low_cut_hz, 2)
    y = compress(y, -16.0, 2.5, 0.004, 0.09)
    y = saturate(normalized(y), drive)
    return reverb(y, 0.35, 0.003, room_wet, 300.0, 8000.0, seed)


def thump(hz, decay_s, length_s=0.5):
    n = seconds(length_s)
    t = time_axis(n)
    return np.sin(2 * np.pi * hz * t * (1 + 0.6 * np.exp(-t / 0.01))) * env_exp(n, decay_s, 0.01)


def group_clap(library, offsets_s=(0.0, 0.007, 0.013), gains=(1.0, 0.8, 0.7)):
    takes = [library.hit("bp-handclap-vl2-rr{}".format(i + 1)) for i in range(3)]
    return mix(*[(delayed(take, offset), gain) for take, offset, gain in zip(takes, offsets_s, gains)])


def reverse_swell(x, length_s, fade_s=0.03):
    tail = fade_out(x[: seconds(length_s + fade_s)], fade_s)
    return reverse(tail)[-seconds(length_s):]


def scratch(x, length_s=0.75, strokes_hz=3.2, depth=2.6, start_s=0.03):
    n = seconds(length_s)
    t = time_axis(n)
    rate = depth * np.sin(2 * np.pi * strokes_hz * t)
    position = np.clip(seconds(start_s) + np.cumsum(rate), 0, len(x) - 2)
    cut = 0.25 + 0.75 * (np.sin(2 * np.pi * strokes_hz * 2 * t + 0.4) > -0.6)
    return np.interp(position, np.arange(len(x)), x) * lp(cut.astype(float), 400.0, 1)


def tape_stop(x, stop_s=0.75):
    n = seconds(stop_s)
    t = time_axis(n)
    rate = np.clip((1 - t / stop_s) ** 1.3, 0.015, 1.0)
    return varispeed(pad_to(x, int(n * 1.2)), rate)


def build_edm(library):
    s = {}
    kick = sv.kick(0.6, 900.0, 170.0, 55.0, 0.004, 0.045, 0.05, 0.17, click=0.3, drive=2.4, seed=101, tail_s=0.28)
    s[0] = Slot("kick", eq(kick, ("peak", 250.0, -2.5, 1.0), ("peak", 3800.0, 2.5, 1.2)), "house kick tuned to A1 (55 Hz): sine sweep 900 to 170 to 55 Hz, beater click, tanh drive", pitch="A1")
    s[1] = Slot("rim", reverb(sv.synth_rim(0.14, seed=102), 0.3, 0.002, 0.12), "808-style rim: 1.72 kHz and 495 Hz partials with a noise click")
    body = sv.tonal_snare(0.45, 195.0, 0.06, 0.15, 900.0, 10000.0, 0.55, 0.95, 1.8, seed=103)
    layer = sv.clap(0.45, seed=104, room_s=0.3, room_wet=0.2)
    s[2] = Slot("snare", reverb(mix((normalized(body), 1.0), (normalized(layer), 0.45)), 0.7, 0.008, 0.15, seed=103), "tonal snare (195 Hz body, band noise) layered with a synth clap, short plate")
    s[3] = Slot("clap", sv.clap(0.65, 4, 0.0105, 0.0045, 0.14, 1250.0, 1.1, seed=105, room_s=0.6, room_wet=0.32), "four-burst analog-style clap, 1.25 kHz band, room tail")
    big = sv.tonal_snare(0.5, 180.0, 0.08, 0.2, 700.0, 9000.0, 0.7, 0.9, 2.2, seed=106)
    handclap = hp(library.hit("bp-handclap-vl2-rr1"), 500.0, 2)
    s[4] = Slot("snare-room", reverb(mix((normalized(big), 1.0), (handclap, 0.5)), 1.2, 0.01, 0.3, seed=106), "big-room snare: synth snare plus a real handclap through a large plate, tail cut short", (SYNTH, "bp-handclap-vl2-rr1"), max_s=0.6)
    s[5] = Slot("tom-a2", sv.synth_tom(0.5, midi_hz(45), 0.2, seed=107), "synth tom on A2", pitch="A2")
    s[7] = Slot("tom-c3", sv.synth_tom(0.45, midi_hz(48), 0.18, seed=108), "synth tom on C3", pitch="C3")
    s[9] = Slot("tom-e3", sv.synth_tom(0.4, midi_hz(52), 0.16, seed=109), "synth tom on E3", pitch="E3")
    s[6] = Slot("hat-closed", sv.metal_hat(0.12, 0.032, 1.0, 9800.0, 7200.0, 0.45, seed=110), "808-style closed hat: six square oscillators plus noise, high-passed")
    s[8] = Slot("hat-tick", sv.metal_hat(0.09, 0.016, 1.12, 11000.0, 8500.0, 0.6, seed=111), "very short tick hat")
    s[10] = Slot("hat-open", sv.metal_hat(0.8, 0.26, 1.0, 9000.0, 6500.0, 0.5, attack_s=0.0015, seed=112), "808-style open hat")
    short_kick = sv.kick(0.4, 700.0, 190.0, 55.0, 0.003, 0.028, 0.02, 0.09, click=0.45, drive=3.2, seed=113)
    s[11] = Slot("kick-punch", short_kick, "short punchy kick on A1 for doubles and fills", pitch="A1")
    crash = saturate(biquad(hp(library.hit("vsco-crash-ff"), 250.0, 2), "highshelf", 8000.0, 0.7, 3.0), 1.2)
    s[12] = Slot("crash", crash, "orchestral crash cymbal, high-passed and brightened", ("vsco-crash-ff",), max_s=1.3)
    ride = biquad(hp(library.hit("vd-oh-ride"), 450.0, 2), "highshelf", 9000.0, 0.7, 2.0)
    s[13] = Slot("ride", ride, "ride cymbal (overhead mic), high-passed", ("vd-oh-ride",))
    s[14] = Slot("shaker", sv.synth_shaker(0.14, seed=114), "synth shaker: grainy band-passed noise")
    s[15] = Slot("cowbell", sv.cowbell_808(0.4), "808 cowbell (540 and 800 Hz squares)")
    s[16] = Slot("blip", sv.fm_hit(0.3, 330.0, 1.5, 3.0, 0.03, 0.11, drop=0.35, drop_s=0.006), "FM tech-house blip perc")
    s[17] = Slot("woodblock", sv.modal_wood(0.3, 620.0), "modal synth wood block")
    snap = reverb(transient_boost(hp(library.hit("bp-snap-r-rr1"), 700.0, 2), 4.0), 0.5, 0.004, 0.25, seed=115)
    s[18] = Slot("snap", snap, "finger snap with a short plate", ("bp-snap-r-rr1",))
    s[19] = Slot("bass-a1", sv.saw_bass(0.6, 33, 2600.0, 220.0, 0.09, 0.35, 0.35, 0.6, 1.6, 0.05), "plucked saw bass on A1 with sub sine, ladder filter envelope", pitch="A1")
    s[20] = Slot("stab-am7", sv.supersaw_chord([57, 60, 64, 67], 0.9, 9000.0, 2000.0, 0.18, 0.28, seed=116), "supersaw chord stab, A minor 7 (A3 C4 E4 G4)", max_s=0.9, pitch="Am7")
    s[21] = Slot("downlifter", sv.downlifter(1.2, 9000.0, 180.0, seed=117), "noise downlifter: band-pass sweep 9 kHz to 180 Hz with reverb", max_s=1.2)
    s[22] = Slot("zap", sv.zap(0.35, 4200.0, 70.0, 0.09, 0.16), "laser zap, 4.2 kHz to 70 Hz")
    s[23] = Slot("riser-1bar", sv.riser(4 * 60.0 / 126.0, midi_hz(45), seed=118), "one bar at 126 BPM noise and saw riser, ends on the drop", max_s=2.0, onset_db=-90.0, floor_db=-120.0, fade_s=0.012)
    s[24] = Slot("impact", sv.impact(1.5, 72.0, 31.0, seed=119), "sub-drop impact with noise burst and reverb", max_s=1.5)
    keys = supersaw_keys()
    return KitDesign("edm", "EDM", 126, "A minor", s, keys, 60, "supersaw pluck, 7 detuned saws with a sine at the root, filter envelope, small room (C4)", (SYNTH,), tail_scale=0.88)


def supersaw_keys(note=60, length_s=2.4):
    n = seconds(length_s)
    t = time_axis(n)
    tone = sv.supersaw(note, length_s, 7, 0.16, seed=120) + 0.12 * np.sin(2 * np.pi * midi_hz(note) * t)
    cutoff = 1600.0 + 7400.0 * np.exp(-t / 0.22)
    filtered = swept_svf(tone, cutoff, 0.2, "lp")
    onset = np.clip(t / 0.003, 0.0, 1.0)
    amp = 0.45 * env_attack_decay(n, 0.003, 0.35) + 0.55 * onset * np.exp(-t / 2.5)
    out = saturate(filtered * amp * 1.3, 1.2)
    return lp(reverb(out, 0.8, 0.01, 0.15, 300.0, 9000.0, 121), 12000.0, 2)


def alien_sweep(length_s=1.2):
    n = seconds(length_s)
    t = time_axis(n)
    ratio = 0.5 + 6.5 * (t / length_s) ** 1.5
    carrier = 620.0 * (1 + 0.08 * np.sin(2 * np.pi * 7.0 * t))
    modulator = 5.0 * np.sin(np.cumsum(2 * np.pi * carrier * ratio / SR))
    tone = np.sin(np.cumsum(2 * np.pi * carrier / SR) + modulator) * env_attack_decay(n, 0.01, length_s * 0.45)
    return reverb(saturate(tone, 1.5), 1.1, 0.02, 0.35, 300.0, 9000.0, 212)


def glitch_burst(length_s=0.12, seed=213):
    n = seconds(length_s)
    t = time_axis(n)
    gate = (np.floor(t / 0.0045) % 2 == 0).astype(float)
    gate = lp(gate, 2000.0, 1)
    burst = sv.noise_burst(length_s, 800.0, 12000.0, 0.035, seed) * gate
    return bitcrush(normalized(burst), 6, 8000.0, 0.8)


def psy_tick(length_s=0.06, seed=214):
    n = seconds(length_s)
    t = time_axis(n)
    return hp(noise(n, seed), 4000.0, 2) * env_exp(n, 0.004) + 0.6 * np.sin(2 * np.pi * 2800.0 * t) * env_exp(n, 0.008)


def build_psytrance(library):
    s = {}
    kick = sv.kick(0.35, 1500.0, 210.0, midi_hz(30), 0.0018, 0.022, 0.03, 0.075, click=0.45, drive=4.2, seed=201)
    s[0] = Slot("kick", eq(kick, ("peak", 100.0, 2.0, 1.2), ("peak", 2500.0, 2.0, 1.0)), "tight psy kick tuned to F#1 (46 Hz): fast 1.5 kHz sweep, hard click, short tail", pitch="F#1")
    s[1] = Slot("tick", psy_tick(), "metallic tick rim")
    s[2] = Slot("snare", reverb(sv.tonal_snare(0.4, 240.0, 0.04, 0.075, 1500.0, 12000.0, 0.45, 1.0, 2.0, seed=203), 0.8, 0.008, 0.15, seed=203), "bright tight snare with plate")
    s[3] = Slot("clap", sv.clap(0.8, 5, 0.009, 0.004, 0.12, 1500.0, 1.0, seed=204, room_s=0.9, room_wet=0.42), "five-burst crisp clap with long room")
    s[4] = Slot("snare-verb", reverb(sv.tonal_snare(0.5, 210.0, 0.05, 0.16, 1000.0, 11000.0, 0.5, 1.0, 2.6, seed=205), 1.6, 0.012, 0.45, seed=205), "breakdown snare through a large reverb, tail cut short", max_s=0.6)
    for index, note, label in ((5, 42, "F#2"), (7, 45, "A2"), (9, 49, "C#3")):
        s[index] = Slot("tom-" + label.lower().replace("#", "s"), sv.fm_hit(0.45, midi_hz(note), 1.0, 2.2, 0.05, 0.2, drop=1.2, drop_s=0.04, drive=1.5), "FM tribal tom on " + label, pitch=label)
    s[6] = Slot("hat-closed", sv.metal_hat(0.08, 0.02, 1.3, 11000.0, 8500.0, 0.55, seed=206), "crisp closed hat")
    tick_n = seconds(0.05)
    s[8] = Slot("hat-tick", hp(noise(tick_n, 215), 9000.0, 4) * env_exp(tick_n, 0.008), "ultra-short noise tick")
    s[10] = Slot("hat-open", sv.metal_hat(0.35, 0.085, 1.2, 10000.0, 7000.0, 0.5, attack_s=0.002, seed=207), "short offbeat open hat")
    full = sv.kick(0.6, 1100.0, 180.0, midi_hz(30), 0.003, 0.05, 0.07, 0.2, click=0.35, drive=2.2, seed=208, tail_s=0.35)
    s[11] = Slot("kick-boom", full, "full-on boomy kick on F#1 for breakdowns", pitch="F#1")
    china = saturate(biquad(hp(library.hit("brd-china"), 500.0, 2), "highshelf", 9000.0, 0.7, 3.0), 1.3)
    s[12] = Slot("china", china, "18-inch china cymbal, high-passed and driven", ("brd-china",), max_s=1.3)
    bell = biquad(hp(library.hit("brd-ride-bell"), 900.0, 2), "highshelf", 10000.0, 0.7, 2.0)
    s[13] = Slot("ride-bell", bell, "22-inch ride bell, high-passed", ("brd-ride-bell",))
    s[14] = Slot("shaker", sv.synth_shaker(0.1, 0.004, 0.03, 7000.0, 15000.0, seed=209), "tight synth shaker")
    s[15] = Slot("acid-blip", sv.acid_note(54, 0.2, 300.0, 4000.0, 0.05, 0.85, 2.5, 0.02, 0.08), "303-style acid blip on F#3", pitch="F#3")
    s[16] = Slot("fm-metal", sv.fm_hit(0.25, 740.0, 3.53, 6.0, 0.02, 0.07, drop=0.5, drop_s=0.004), "inharmonic FM metal perc")
    s[17] = Slot("pew", sv.fm_hit(0.3, 300.0, 0.5, 2.0, 0.05, 0.12, drop=3.0, drop_s=0.03), "pitch-dive pew tom")
    s[18] = Slot("glitch", glitch_burst(), "gated 6-bit noise glitch")
    s[19] = Slot("bass-fs1", sv.saw_bass(0.17, 30, 1400.0, 180.0, 0.035, 0.2, 0.09, 0.8, 1.8, 0.02), "rolling psy bass note on F#1, one sixteenth long", pitch="F#1")
    s[20] = Slot("acid-stab", reverb(sv.acid_note(42, 0.5, 250.0, 6000.0, 0.15, 0.92, 3.5, 0.1, 0.25), 0.9, 0.01, 0.25, seed=216), "screaming acid squelch on F#2", max_s=0.9, pitch="F#2")
    s[21] = Slot("alien-sweep", alien_sweep(), "FM sweep with rising modulator ratio", max_s=1.2)
    s[22] = Slot("zap", sv.zap(0.4, 6000.0, 120.0, 0.15, 0.25, 1.5, 3.0), "long FM laser zap")
    s[23] = Slot("riser-1bar", sv.riser(4 * 60.0 / 145.0, midi_hz(42), seed=210), "one bar at 145 BPM noise and saw riser", max_s=2.0, onset_db=-90.0, floor_db=-120.0, fade_s=0.012)
    s[24] = Slot("impact", sv.impact(1.5, 80.0, 34.0, seed=211), "sub-drop impact with reverb", max_s=1.5)
    keys = psy_acid_keys()
    return KitDesign("psytrance", "Psytrance", 145, "F# minor (Phrygian)", s, keys, 60, "acid lead: saw through a resonant ladder filter with envelope and drive (C4)", (SYNTH,), tail_scale=0.82)


def psy_acid_keys(note=60, length_s=1.9):
    lead = sv.acid_note(note, length_s, 520.0, 5200.0, 0.22, 0.78, 2.2, 0.3, 1.3)
    return lp(reverb(lead, 0.6, 0.01, 0.12, 300.0, 8000.0, 217), 12000.0, 2)


def rhodes_dm9(library):
    voices = [
        (library.hit("jr-d3"), 0.0, 0.0, 1.0),
        (library.hit("jr-g3"), -2.0, 0.012, 0.8),
        (library.hit("jr-b3"), -2.0, 0.022, 0.75),
        (library.hit("jr-b3"), 1.0, 0.03, 0.7),
        (library.hit("jr-d4"), 2.0, 0.038, 0.65),
    ]
    return mix(*[(delayed(repitch(x[: seconds(1.6)], semis), offset), gain) for x, semis, offset, gain in voices])


def build_lofi(library):
    s = {}
    kick = stack((library.hit("vd-kickmic-kick"), 1.0), (library.hit("vd-lofi-kick"), 0.8))
    kick = mix((normalized(kick), 1.0), (thump(55.0, 0.16), 0.35))
    kick = eq(kick, ("lowshelf", 80.0, 2.0, 0.7), ("peak", 400.0, -3.0, 1.0))
    s[0] = Slot("kick", lofi_drum(kick, 6500.0, 11, 22050.0, 0.3), "acoustic kick (close and vintage mics) with a 55 Hz thump, tape drive, 11-bit grit", ("vd-kickmic-kick", "vd-lofi-kick"))
    s[1] = Slot("rim", lofi_drum(library.hit("vd-lofi-crossstick"), 7000.0), "cross-stick through the vintage mic", ("vd-lofi-crossstick",))
    snare = stack((library.hit("vd-snaremic-snare"), 1.0), (library.hit("vd-lofi-snare"), 0.8))
    snare = eq(snare, ("lowshelf", 200.0, 2.0, 0.7), ("peak", 900.0, -2.0, 1.0))
    s[2] = Slot("snare", reverb(lofi_drum(snare, 7000.0), 0.4, 0.004, 0.12, seed=301), "acoustic snare (close and vintage mics), warm and crushed", ("vd-snaremic-snare", "vd-lofi-snare"))
    clap = hp(group_clap(library), 350.0, 2)
    s[3] = Slot("clap", reverb(lofi_drum(clap, 6500.0), 0.6, 0.006, 0.25, seed=302), "three real handclaps stacked, dusty", ("bp-handclap-vl2-rr1", "bp-handclap-vl2-rr2", "bp-handclap-vl2-rr3"))
    s[4] = Slot("snare-brush", lofi_drum(library.hit("brd-brush-top"), 6500.0), "brushed 14-inch snare", ("brd-brush-top",))
    s[5] = Slot("tom-low", lofi_drum(library.hit("vd-lofi-ltom"), 6500.0), "floor tom, vintage mic", ("vd-lofi-ltom",))
    s[7] = Slot("tom-mid", lofi_drum(repitch(library.hit("vd-lofi-htom"), -3.0), 6500.0), "rack tom tuned down 3 semitones", ("vd-lofi-htom",))
    s[9] = Slot("tom-high", lofi_drum(library.hit("vd-lofi-htom"), 6500.0), "rack tom, vintage mic", ("vd-lofi-htom",))
    s[6] = Slot("hat-closed", lofi_drum(library.hit("vd-lofi-hh-closed"), 8000.0), "closed hat, vintage mic", ("vd-lofi-hh-closed",))
    s[8] = Slot("hat-pedal", lofi_drum(library.hit("vd-lofi-hh-pedal"), 8000.0), "pedal hat", ("vd-lofi-hh-pedal",), onset_db=-14.0)
    s[10] = Slot("hat-half", lofi_drum(library.hit("vd-lofi-hh-half"), 8000.0), "half-open hat", ("vd-lofi-hh-half",), max_s=0.7)
    dusty = eq(library.hit("brd-kick-close"), ("lowshelf", 60.0, 2.0, 0.7))
    s[11] = Slot("kick-dusty", lofi_drum(dusty, 4500.0, 10, 22050.0, 0.5), "24-inch kick, low-passed and 10-bit", ("brd-kick-close",))
    s[12] = Slot("crash", lofi_drum(library.hit("vd-lofi-crash"), 8000.0), "crash, vintage mic", ("vd-lofi-crash",), max_s=1.3)
    s[13] = Slot("ride", lofi_drum(library.hit("vd-lofi-ride"), 8500.0), "ride, vintage mic", ("vd-lofi-ride",))
    s[14] = Slot("shaker", lofi_drum(library.hit("vd-shaker"), 9000.0), "shaker", ("vd-shaker",))
    s[15] = Slot("tambourine", lofi_drum(library.hit("vd-tambourine"), 9000.0), "tambourine shake", ("vd-tambourine",))
    s[16] = Slot("bongo", lofi_drum(library.hit("vd-bongo-hi"), 7500.0), "high bongo", ("vd-bongo-hi",))
    s[17] = Slot("fingerclap", reverb(lofi_drum(library.hit("bp-fingerclap-vl2-rr1"), 7500.0), 0.4, 0.004, 0.2, seed=303), "finger clap", ("bp-fingerclap-vl2-rr1",))
    s[18] = Slot("snap", reverb(lofi_drum(library.hit("bp-snap-r-rr1"), 7500.0), 0.6, 0.004, 0.3, seed=304), "finger snap with room", ("bp-snap-r-rr1",))
    bass = lp(sv.sub_bass(38, 0.7, 0.45, 1.6, 0.25), 900.0, 2)
    s[19] = Slot("bass-d2", saturate(bass, 1.3, 0.02), "round sub bass on D2 with soft harmonics", max_s=0.7, pitch="D2")
    chord = rhodes_dm9(library)
    s[20] = Slot("rhodes-dm9", lofi_keys(chord, 305), "Rhodes D minor 9 chord (D3 F3 A3 C4 E4) built from jRhodes3d notes, strummed, wow and flutter", ("jr-d3", "jr-g3", "jr-b3", "jr-d4"), max_s=1.1, pitch="Dm9")
    crackle = fade_out(fade_in(vinyl_crackle(seconds(1.2), 14.0, 0.06, 0.012, 306), 0.03), 0.15)
    s[21] = Slot("vinyl", crackle, "vinyl crackle and hiss texture", max_s=1.2, onset_db=-30.0, floor_db=-120.0, fade_s=0.15)
    s[22] = Slot("tape-stop", lofi_keys(tape_stop(chord, 0.75), 307), "tape stop on the Rhodes chord", ("jr-d3", "jr-g3", "jr-b3", "jr-d4"), max_s=1.0)
    swell = reverse_swell(lofi_drum(library.hit("vd-lofi-crash"), 8000.0), 2 * 60.0 / 82.0)
    s[23] = Slot("reverse-crash", swell, "reversed crash, two beats at 82 BPM", ("vd-lofi-crash",), max_s=2.0, onset_db=-90.0, floor_db=-120.0, fade_s=0.008)
    boom = mix((normalized(kick), 1.0), (normalized(snare), 0.6), (shorten(library.hit("vd-lofi-crash"), 1.0, 0.4), 0.3))
    s[24] = Slot("dusty-boom", lofi_drum(reverb(boom, 1.8, 0.01, 0.4, 200.0, 6000.0, 308), 6000.0), "kick, snare and crash through a long dark reverb", ("vd-kickmic-kick", "vd-lofi-kick", "vd-snaremic-snare", "vd-lofi-snare", "vd-lofi-crash"), max_s=1.5)
    keys = lofi_keys(repitch(library.hit("jr-b3")[: seconds(3.6)], 1.0), 309)
    return KitDesign("lofi", "Lo-fi", 82, "D minor", s, keys, 60, "dusty Rhodes Mark I (jRhodes3d B3, mid velocity, raised a semitone to C4) with tape drive, wow and flutter", ("jr-b3",), keys_max_s=3.0)


def horn_cm9(library):
    voices = [
        (library.hit("vsco-horn-c3"), 0.0, 1.0),
        (library.hit("vsco-trombone-f3"), -2.0, 0.8),
        (library.hit("vsco-trumpet-g3"), 0.0, 0.75),
        (library.hit("vsco-trumpet-as3"), 0.0, 0.7),
        (library.hit("vsco-trumpet-d4"), 0.0, 0.55),
    ]
    return mix(*[(repitch(x[: seconds(1.0)], semis) if semis else x[: seconds(1.0)], gain) for x, semis, gain in voices])


HORN_SOURCES = ("vsco-horn-c3", "vsco-trombone-f3", "vsco-trumpet-g3", "vsco-trumpet-as3", "vsco-trumpet-d4")


def build_boombap(library):
    s = {}
    kick = stack((library.hit("brd-kick-close"), 1.0), (library.hit("brd-kick-oh"), 0.35))
    kick = transient_boost(kick, -9.0, 0.0005, 0.03)
    kick = mix((normalized(kick), 1.0), (thump(midi_hz(36), 0.17, 0.6), 0.3))
    kick = hp(eq(kick, ("peak", 72.0, 4.0, 0.9), ("peak", 350.0, -3.0, 1.0), ("peak", 3500.0, 3.0, 1.0)), 32.0, 2)
    kick = compress(boombap_drum(kick, 1.8), -14.0, 3.0, 0.003, 0.08)
    s[0] = Slot("kick", kick, "24-inch kick (close and overhead) with its beater spike tamed, a C2 (65 Hz) thump under it, SP-1200 style 12-bit 26 kHz", ("brd-kick-close", "brd-kick-oh"))
    s[1] = Slot("rim", boombap_drum(library.hit("brd-sidestick-top")), "side stick, 12-bit", ("brd-sidestick-top",))
    snare = stack((library.hit("brd-snare-top"), 1.0), (library.hit("brd-snare-btm"), 0.5), (library.hit("brd-snare-oh"), 0.45))
    snare = eq(snare, ("peak", 220.0, 2.0, 1.0), ("peak", 5000.0, 3.0, 1.0))
    s[2] = Slot("snare", reverb(boombap_drum(snare, 1.9), 0.35, 0.003, 0.1, seed=401), "14-inch snare (top, bottom, overhead), cracked and 12-bit", ("brd-snare-top", "brd-snare-btm", "brd-snare-oh"))
    clap = mix((normalized(group_clap(library, (0.0, 0.006, 0.011))), 1.0), (library.hit("brd-snare-btm"), 0.25))
    s[3] = Slot("clap", reverb(boombap_drum(hp(clap, 250.0, 2)), 0.5, 0.004, 0.2, seed=402), "three real handclaps over snare wires, 12-bit", ("bp-handclap-vl2-rr1", "bp-handclap-vl2-rr2", "bp-handclap-vl2-rr3", "brd-snare-btm"))
    rimshot = stack((library.hit("brd-rimshot-top"), 1.0), (library.hit("brd-rimshot-oh"), 0.5))
    s[4] = Slot("snare-rimshot", boombap_drum(rimshot, 2.0), "rimshot snare, 12-bit", ("brd-rimshot-top", "brd-rimshot-oh"))
    s[5] = Slot("tom-low", boombap_drum(library.hit("brd-tom22"), 1.5), "22-inch floor tom", ("brd-tom22",))
    s[7] = Slot("tom-mid", boombap_drum(library.hit("brd-tom18"), 1.5), "18-inch tom", ("brd-tom18",))
    s[9] = Slot("tom-high", boombap_drum(library.hit("brd-tom15"), 1.5), "15-inch tom", ("brd-tom15",))
    s[6] = Slot("hat-closed", boombap_drum(library.hit("brd-hh-tight"), 1.3), "tight closed hat", ("brd-hh-tight",))
    s[8] = Slot("hat-pedal", boombap_drum(library.hit("brd-hh-chik"), 1.3), "foot chick", ("brd-hh-chik",))
    s[10] = Slot("hat-open", boombap_drum(library.hit("brd-hh-quarter"), 1.3), "quarter-open hat", ("brd-hh-quarter",), max_s=0.6)
    alt = eq(library.hit("vd-kickmic-kick"), ("lowshelf", 60.0, 3.0, 0.7), ("peak", 300.0, -4.0, 1.0))
    s[11] = Slot("kick-round", boombap_drum(alt, 2.2), "round acoustic kick (close mic), 12-bit", ("vd-kickmic-kick",))
    s[12] = Slot("crash", boombap_drum(library.hit("brd-crash"), 1.2, 0.6), "17-inch crash", ("brd-crash",), max_s=1.3)
    s[13] = Slot("ride", boombap_drum(library.hit("brd-ride"), 1.2, 0.6), "22-inch ride", ("brd-ride",))
    s[14] = Slot("maracas", boombap_drum(library.hit("vsco-maraca"), 1.2), "maracas", ("vsco-maraca",), onset_db=-14.0)
    s[15] = Slot("tambourine", boombap_drum(library.hit("vsco-tambourine"), 1.3), "tambourine hit", ("vsco-tambourine",))
    s[16] = Slot("cowbell", boombap_drum(library.hit("vd-cowbell"), 1.4), "cowbell", ("vd-cowbell",))
    s[17] = Slot("conga", boombap_drum(library.hit("vd-conga"), 1.4), "conga open tone", ("vd-conga",))
    s[18] = Slot("claves", boombap_drum(library.hit("vsco-claves"), 1.3), "claves", ("vsco-claves",))
    bass = lp(library.hit("kbb-bass-c2"), 1400.0, 2)
    bass = sp1200(saturate(compress(bass, -18.0, 3.0, 0.01, 0.15), 1.4), 0.4)
    s[19] = Slot("bass-c2", bass, "fingered electric bass on C2, warm and 12-bit", ("kbb-bass-c2",), max_s=0.9, pitch="C2")
    horns = horn_cm9(library)
    s[20] = Slot("horns-cm9", reverb(boombap_drum(horns, 1.5, 0.8), 0.5, 0.006, 0.15, seed=403), "brass stab, C minor 9 (horn C4, trombone Eb4, trumpets G4 Bb4 D5)", HORN_SOURCES, max_s=0.9, pitch="Cm9")
    s[21] = Slot("scratch", boombap_drum(scratch(normalized(horns)), 1.6, 0.7), "baby scratch on the horn stab", HORN_SOURCES, max_s=0.8)
    reverse_rim = reverse(reverb(rimshot, 1.2, 0.01, 0.5, 300.0, 7000.0, 404)[: seconds(0.9)])
    s[22] = Slot("reverse-snare", boombap_drum(reverse_rim, 1.4, 0.7), "reversed rimshot reverb tail", ("brd-rimshot-top", "brd-rimshot-oh"), max_s=0.9, onset_db=-90.0, floor_db=-120.0, fade_s=0.008)
    swell = reverse_swell(boombap_drum(library.hit("brd-crash"), 1.2, 0.6), 2 * 60.0 / 90.0)
    s[23] = Slot("reverse-crash", swell, "reversed crash, two beats at 90 BPM", ("brd-crash",), max_s=2.0, onset_db=-90.0, floor_db=-120.0, fade_s=0.008)
    boom = mix((normalized(kick), 1.0), (shorten(library.hit("brd-crash"), 1.2, 0.5), 0.45), (thump(midi_hz(24) * 1.0, 0.6, 1.4), 0.5))
    s[24] = Slot("boom", boombap_drum(reverb(boom, 1.4, 0.01, 0.3, 200.0, 7000.0, 405), 1.5), "kick, crash and C1 sub through a short hall", ("brd-kick-close", "brd-kick-oh", "brd-crash"), max_s=1.5)
    keys = dusty_piano(library.hit("vsco-upright-c4-mf")[: seconds(3.4)])
    return KitDesign("boombap", "Boom bap", 90, "C minor", s, keys, 60, "upright piano middle C, warmed, lightly driven and 12-bit blended", ("vsco-upright-c4-mf",), keys_max_s=3.0)


def build_percussive(library):
    s = {}
    bass_drum = shorten(library.hit("vsco-bassdrum"), 0.45, 0.2)
    kick = mix((library.hit("ggp-cajon-sr1"), 1.0), (bass_drum, 0.45))
    s[0] = Slot("cajon-bass", natural_perc(kick, seed=501), "cajon bass stroke layered with a concert bass drum", ("ggp-cajon-sr1", "vsco-bassdrum"))
    s[1] = Slot("claves", natural_perc(library.hit("vsco-claves"), seed=502), "claves", ("vsco-claves",))
    s[2] = Slot("cajon-slap", natural_perc(transient_boost(library.hit("ggp-cajon-sl3"), 3.0), seed=503), "cajon slap", ("ggp-cajon-sl3",))
    s[3] = Slot("handclaps", reverb(natural_perc(group_clap(library, (0.0, 0.005, 0.012)), seed=504), 0.6, 0.005, 0.2, seed=504), "three real handclaps stacked", ("bp-handclap-vl2-rr1", "bp-handclap-vl2-rr2", "bp-handclap-vl2-rr3"))
    s[4] = Slot("slapstick", natural_perc(library.hit("vsco-slapstick"), seed=505), "slapstick whip crack", ("vsco-slapstick",))
    s[5] = Slot("tumba", natural_perc(library.hit("vsco-tumba"), seed=506), "tumba (low conga)", ("vsco-tumba",))
    s[7] = Slot("conga", natural_perc(library.hit("vsco-conga"), seed=507), "conga open tone", ("vsco-conga",))
    s[9] = Slot("quinto", natural_perc(library.hit("vsco-quinto"), seed=508), "quinto (high conga)", ("vsco-quinto",))
    s[6] = Slot("shaker-short", natural_perc(library.hit("vd-shaker"), seed=509), "short shaker", ("vd-shaker",))
    s[8] = Slot("cabasa", natural_perc(library.hit("vd-cabasa"), seed=510), "cabasa rub", ("vd-cabasa",))
    s[10] = Slot("tambourine", natural_perc(library.hit("vsco-tambourine"), seed=511), "tambourine hit with jingle tail", ("vsco-tambourine",), max_s=0.7)
    s[11] = Slot("stomp", natural_perc(hp(library.hit("bp-stomp-r-vl2-rr1"), 42.0, 4), seed=512, low_cut_hz=42.0), "foot stomp on a wooden floor", ("bp-stomp-r-vl2-rr1",))
    s[12] = Slot("suspended-cymbal", natural_perc(library.hit("vsco-suscymbal-hit"), room_wet=0.04, seed=513), "suspended cymbal, mallet hit", ("vsco-suscymbal-hit",), max_s=1.3)
    s[13] = Slot("agogo", natural_perc(library.hit("vd-agogo"), seed=514), "agogo bell, high", ("vd-agogo",))
    s[14] = Slot("maracas", natural_perc(library.hit("vsco-maraca"), seed=515), "maracas", ("vsco-maraca",), onset_db=-14.0)
    s[15] = Slot("cowbell", natural_perc(library.hit("vsco-cowbell"), seed=516), "cowbell", ("vsco-cowbell",))
    s[16] = Slot("bongo", natural_perc(library.hit("vd-bongo-hi"), seed=517), "high bongo", ("vd-bongo-hi",))
    s[17] = Slot("log-drum", natural_perc(library.hit("vsco-logdrum-hi"), seed=518), "slit log drum", ("vsco-logdrum-hi",))
    s[18] = Slot("cheek-pop", natural_perc(library.hit("bp-cheek-rout-rr1"), seed=519), "mouth and cheek pop", ("bp-cheek-rout-rr1",))
    s[19] = Slot("bobobo-bass", natural_perc(library.hit("ggp-bobobo-bass"), seed=520, low_cut_hz=28.0), "bobobo bass drum", ("ggp-bobobo-bass",))
    s[20] = Slot("brake-drum", natural_perc(library.hit("vsco-brakedrum"), seed=521), "brake drum struck with a hammer", ("vsco-brakedrum",))
    s[21] = Slot("guiro", natural_perc(library.hit("vsco-guiro"), seed=522), "guiro scrape", ("vsco-guiro",))
    s[22] = Slot("vibraslap", natural_perc(library.hit("vsco-vibraslap"), seed=523), "vibraslap rattle", ("vsco-vibraslap",), max_s=1.0)
    s[23] = Slot("cymbal-swell", cymbal_swell(library), "suspended cymbal crescendo cut to end on its peak", ("vsco-suscymbal-cresc",), max_s=2.0, onset_db=-90.0, floor_db=-120.0, fade_s=0.06)
    gong = mix((shorten(library.hit("vsco-gong"), 1.6, 0.6), 1.0), (shorten(library.hit("vsco-timpani"), 1.6, 0.6), 0.6), (bass_drum, 0.5))
    s[24] = Slot("gong-hit", natural_perc(gong, room_wet=0.05, seed=524, low_cut_hz=28.0), "gong, timpani and bass drum together", ("vsco-gong", "vsco-timpani", "vsco-bassdrum"), max_s=1.5)
    marimba = repitch(library.hit("vsco-marimba-b3")[: seconds(2.4)], 1.0)
    keys = compress(hp(normalized(marimba), 60.0, 2), -14.0, 2.0, 0.003, 0.2)
    return KitDesign("percussive", "Percussive", 110, "any", s, keys, 60, "concert marimba B3 (outrigger mallets, loud) raised a semitone to C4", ("vsco-marimba-b3",), tail_scale=0.92)


def cymbal_swell(library, length_s=1.3, after_peak_s=0.06):
    x = library.load("vsco-suscymbal-cresc")
    window = seconds(0.02)
    power = np.convolve(x ** 2, np.ones(window) / window, mode="same")
    peak = int(np.argmax(power))
    start = max(0, peak - seconds(length_s - after_peak_s))
    return normalized(x[start: peak + seconds(after_peak_s)])


KIT_BUILDERS = (
    ("edm", build_edm),
    ("psytrance", build_psytrance),
    ("lofi", build_lofi),
    ("boombap", build_boombap),
    ("percussive", build_percussive),
)
