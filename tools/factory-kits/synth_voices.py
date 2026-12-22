import numpy as np

from audio_dsp import (
    SR, bp, biquad, env_attack_decay, env_exp, hp, ladder, lp, midi_hz, noise, poly_blep_saw,
    poly_blep_square, reverb, saturate, seconds, sweep_phase, swept_svf, time_axis,
)

TR808_METAL_HZ = (205.3, 304.4, 369.6, 522.7, 540.0, 800.0)


def kick(length_s, start_hz, knee_hz, end_hz, knee_s, drop_s, hold_s, decay_s, click=0.3, drive=2.0, seed=1, tail_s=None):
    n = seconds(length_s)
    t = time_axis(n)
    freq = end_hz + (knee_hz - end_hz) * np.exp(-t / drop_s) + (start_hz - knee_hz) * np.exp(-t / knee_s)
    body = np.sin(sweep_phase(freq))
    amp = env_exp(n, decay_s, hold_s)
    if tail_s:
        amp = np.maximum(amp, 0.25 * env_exp(n, tail_s, hold_s))
    beater = hp(noise(n, seed), 2500.0, 2) * env_exp(n, 0.0012) * click
    knock = np.sin(sweep_phase(np.full(n, knee_hz * 1.9))) * env_exp(n, 0.006) * click * 0.6
    out = saturate(body * amp + beater + knock, drive)
    return hp(out, 24.0, 2)


def tonal_snare(length_s, tone_hz, tone_decay_s, noise_decay_s, noise_low_hz, noise_high_hz, tone_level=0.6, noise_level=0.9, drive=1.8, seed=2):
    n = seconds(length_s)
    t = time_axis(n)
    freq = tone_hz * (1 + 0.5 * np.exp(-t / 0.012))
    tone = (np.sin(sweep_phase(freq)) + 0.45 * np.sin(sweep_phase(freq * 1.53))) * env_exp(n, tone_decay_s)
    rattle = bp(noise(n, seed), noise_low_hz, noise_high_hz, 2) * env_attack_decay(n, 0.0004, noise_decay_s)
    crack = hp(noise(n, seed + 100), 3000.0, 2) * env_exp(n, 0.003)
    return saturate(tone * tone_level + rattle * noise_level + crack * 0.5, drive)


def clap(length_s, bursts=4, spacing_s=0.0105, burst_decay_s=0.0045, tail_decay_s=0.13, center_hz=1250.0, q=1.1, seed=3, room_s=0.45, room_wet=0.35):
    n = seconds(length_s)
    t = time_axis(n)
    rng = np.random.default_rng(seed)
    env = np.zeros(n)
    for i in range(bursts - 1):
        start = i * spacing_s * rng.uniform(0.85, 1.15)
        env += (t >= start) * np.exp(-np.maximum(t - start, 0.0) / burst_decay_s) * rng.uniform(0.75, 1.0)
    last = (bursts - 1) * spacing_s
    env += (t >= last) * np.exp(-np.maximum(t - last, 0.0) / tail_decay_s)
    source = noise(n, seed)
    body = biquad(source, "bp", center_hz, q) * 2.2 + hp(source, 3200.0, 2) * 0.35
    dry = saturate(body * env, 1.6)
    return reverb(dry, room_s, 0.004, room_wet, 400.0, 9000.0, seed)


def metallic_bank(n, scale=1.0):
    return sum(poly_blep_square(hz * scale, n, phase0=i * 0.17) for i, hz in enumerate(TR808_METAL_HZ))


def metal_hat(length_s, decay_s, scale=1.0, band_hz=9500.0, low_cut_hz=7000.0, noise_mix=0.45, attack_s=0.0002, seed=4):
    n = seconds(length_s)
    metal = metallic_bank(n, scale)
    metal = biquad(metal, "bp", band_hz, 0.9)
    metal = hp(metal, low_cut_hz, 4)
    hiss = hp(noise(n, seed), low_cut_hz, 4)
    metal /= np.max(np.abs(metal)) + 1e-9
    hiss /= np.max(np.abs(hiss)) + 1e-9
    return (metal * (1 - noise_mix) + hiss * noise_mix) * env_attack_decay(n, attack_s, decay_s)


def cowbell_808(length_s=0.4, scale=1.0, seed=5):
    n = seconds(length_s)
    tone = poly_blep_square(540.0 * scale, n) + poly_blep_square(800.0 * scale, n, 0.3)
    tone = biquad(tone, "bp", 2600.0 * scale, 0.8) + 0.35 * biquad(tone, "bp", 800.0 * scale, 2.0)
    env = 0.7 * env_exp(n, 0.012) + 0.3 * env_exp(n, 0.16)
    return saturate(tone * env, 1.4)


def synth_tom(length_s, pitch_hz, decay_s, bend=0.7, bend_s=0.03, noise_level=0.15, drive=1.4, seed=6):
    n = seconds(length_s)
    t = time_axis(n)
    freq = pitch_hz * (1 + bend * np.exp(-t / bend_s))
    body = np.sin(sweep_phase(freq)) + 0.25 * np.sin(sweep_phase(freq * 1.5))
    skin = bp(noise(n, seed), 800.0, 6000.0, 2) * env_exp(n, 0.012) * noise_level
    return saturate(body * env_exp(n, decay_s) + skin, drive)


def synth_rim(length_s=0.12, seed=7):
    n = seconds(length_s)
    t = time_axis(n)
    tone = np.sin(2 * np.pi * 1720.0 * t) * 0.7 + np.sin(2 * np.pi * 495.0 * t) * 0.6
    click = hp(noise(n, seed), 2000.0, 2) * env_exp(n, 0.0015)
    out = tone * env_exp(n, 0.011) + click * 0.6
    return bp(saturate(out, 2.2), 380.0, 9000.0, 2)


def synth_shaker(length_s=0.14, attack_s=0.012, decay_s=0.045, low_hz=5200.0, high_hz=14000.0, seed=8):
    n = seconds(length_s)
    grains = noise(n, seed) * (np.random.default_rng(seed + 1).random(n) > 0.35)
    return bp(grains, low_hz, high_hz, 2) * env_attack_decay(n, attack_s, decay_s)


def fm_hit(length_s, carrier_hz, ratio, index, index_decay_s, amp_decay_s, drop=0.0, drop_s=0.01, drive=1.3):
    n = seconds(length_s)
    t = time_axis(n)
    freq = carrier_hz * (1 + drop * np.exp(-t / drop_s))
    modulator = np.sin(sweep_phase(freq * ratio)) * index * np.exp(-t / index_decay_s)
    carrier = np.sin(sweep_phase(freq) + modulator)
    return saturate(carrier * env_exp(n, amp_decay_s), drive)


def modal_wood(length_s, base_hz, ratios=(1.0, 2.76, 5.4, 8.93), decays=(0.09, 0.05, 0.025, 0.012), gains=(1.0, 0.5, 0.25, 0.12), seed=9):
    n = seconds(length_s)
    t = time_axis(n)
    out = np.zeros(n)
    for ratio, decay, gain in zip(ratios, decays, gains):
        out += gain * np.sin(2 * np.pi * base_hz * ratio * t) * np.exp(-t / decay)
    return out + hp(noise(n, seed), 2000.0, 2) * env_exp(n, 0.001) * 0.3


def zap(length_s=0.3, start_hz=4200.0, end_hz=70.0, sweep_s=0.09, decay_s=0.16, fm_ratio=0.5, fm_index=1.5):
    n = seconds(length_s)
    t = time_axis(n)
    freq = end_hz + (start_hz - end_hz) * np.exp(-t / sweep_s)
    modulator = fm_index * np.sin(sweep_phase(freq * fm_ratio)) * np.exp(-t / 0.05)
    return saturate(np.sin(sweep_phase(freq) + modulator) * env_exp(n, decay_s), 1.8)


def downlifter(length_s=1.1, start_hz=9000.0, end_hz=180.0, seed=10, verb_s=1.0):
    n = seconds(length_s)
    t = time_axis(n)
    cutoff = end_hz * (start_hz / end_hz) ** (1 - t / length_s)
    swept = swept_svf(noise(n, seed), cutoff, 0.82, "bp")
    env = env_attack_decay(n, 0.004, length_s * 0.38)
    return reverb(swept * env, verb_s, 0.02, 0.35, 300.0, 9000.0, seed)


def riser(length_s, root_hz, low_hz=250.0, high_hz=11000.0, tone_level=0.35, seed=11):
    n = seconds(length_s)
    t = time_axis(n)
    progress = t / length_s
    cutoff = low_hz * (high_hz / low_hz) ** progress
    swept = swept_svf(noise(n, seed), cutoff, 0.7, "bp")
    pitch = root_hz * 2 ** (progress * 1.0)
    tone = sum(poly_blep_saw(pitch * 2 ** (cents / 1200), n, phase0=0.13 * i) for i, cents in enumerate((-14, 0, 13)))
    tone = lp(tone, 6000.0, 2) / 3
    env = 0.06 + 0.94 * progress ** 2.2
    return (swept * 0.9 + tone * tone_level) * env


def impact(length_s=1.4, sub_start_hz=72.0, sub_end_hz=31.0, seed=12, verb_s=2.2):
    n = seconds(length_s)
    t = time_axis(n)
    freq = sub_end_hz + (sub_start_hz - sub_end_hz) * np.exp(-t / 0.25)
    sub = np.sin(sweep_phase(freq)) * env_exp(n, 0.45, 0.04)
    burst = lp(noise(n, seed), 3500.0, 2) * env_exp(n, 0.09)
    crack = hp(noise(n, seed + 1), 1500.0, 2) * env_exp(n, 0.01)
    dry = saturate(sub * 1.0 + burst * 0.7 + crack * 0.4, 1.8)
    return reverb(dry, verb_s, 0.015, 0.3, 200.0, 6000.0, seed)


def saw_bass(length_s, note, cutoff_start_hz, cutoff_end_hz, cutoff_decay_s, resonance, amp_decay_s, sub_level=0.6, drive=1.6, release_s=0.04):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    saws = poly_blep_saw(hz, n) + 0.8 * poly_blep_saw(hz * 2 ** (6 / 1200), n, 0.31)
    cutoff = cutoff_end_hz + (cutoff_start_hz - cutoff_end_hz) * np.exp(-t / cutoff_decay_s)
    filtered = ladder(saws * 0.5, cutoff, resonance, 1.4)
    sub = np.sin(2 * np.pi * hz * t) * sub_level
    amp = env_exp(n, amp_decay_s, 0.0) * np.clip((length_s - t) / release_s, 0.0, 1.0)
    attack = np.clip(t / 0.0015, 0.0, 1.0)
    return saturate((filtered * 2.0 + sub) * amp * attack, drive)


def supersaw(note, length_s, voices=7, spread_semitones=0.19, seed=13):
    n = seconds(length_s)
    hz = midi_hz(note)
    offsets = np.linspace(-spread_semitones, spread_semitones, voices)
    rng = np.random.default_rng(seed)
    out = np.zeros(n)
    for offset in offsets:
        gain = 1.0 if abs(offset) < 1e-9 else 0.72
        out += gain * poly_blep_saw(hz * 2 ** (offset / 12), n, rng.uniform())
    return out / voices


def supersaw_chord(notes, length_s, cutoff_start_hz, cutoff_end_hz, cutoff_decay_s, amp_decay_s, seed=14, verb_s=0.9, verb_wet=0.28):
    n = seconds(length_s)
    t = time_axis(n)
    chord = sum(supersaw(note, length_s, seed=seed + i) for i, note in enumerate(notes))
    chord += 0.35 * sum(poly_blep_saw(midi_hz(note - 12), n) for note in notes[:1])
    cutoff = cutoff_end_hz + (cutoff_start_hz - cutoff_end_hz) * np.exp(-t / cutoff_decay_s)
    filtered = swept_svf(chord, cutoff, 0.25, "lp")
    amp = env_attack_decay(n, 0.002, amp_decay_s)
    return reverb(saturate(filtered * amp * 1.4, 1.2), verb_s, 0.012, verb_wet, 250.0, 9000.0, seed)


def acid_note(note, length_s, cutoff_base_hz, cutoff_peak_hz, env_decay_s, resonance, accent_drive, amp_hold_s, amp_decay_s, waveform="saw", release_s=0.05):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    osc = poly_blep_saw(hz, n) if waveform == "saw" else poly_blep_square(hz, n)
    cutoff = cutoff_base_hz + (cutoff_peak_hz - cutoff_base_hz) * np.exp(-t / env_decay_s)
    filtered = ladder(osc * 0.6, cutoff, resonance, accent_drive)
    amp = env_exp(n, amp_decay_s, amp_hold_s) * np.clip((length_s - t) / release_s, 0.0, 1.0) * np.clip(t / 0.001, 0.0, 1.0)
    return saturate(filtered * amp * 2.5, 1.6)


def fm_pluck(note, length_s, ratio=2.0, index=4.0, index_decay_s=0.15, amp_decay_s=0.6, detune_cents=4.0):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    out = np.zeros(n)
    for cents in (-detune_cents, detune_cents):
        f = hz * 2 ** (cents / 1200)
        modulator = np.sin(2 * np.pi * f * ratio * t) * index * np.exp(-t / index_decay_s)
        out += np.sin(2 * np.pi * f * t + modulator)
    return out * 0.5 * env_attack_decay(n, 0.002, amp_decay_s)


def sub_bass(note, length_s, decay_s=0.5, drive=1.5, harmonics=0.18):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    freq = hz * (1 + 0.08 * np.exp(-t / 0.02))
    phase = sweep_phase(freq)
    tone = np.sin(phase) + harmonics * np.sin(2 * phase) + harmonics * 0.4 * np.sin(3 * phase)
    amp = env_attack_decay(n, 0.006, decay_s) * np.clip((length_s - t) / 0.05, 0.0, 1.0)
    return saturate(tone * amp, drive)


def noise_burst(length_s, low_hz, high_hz, decay_s, seed=15):
    n = seconds(length_s)
    return bp(noise(n, seed), low_hz, high_hz, 2) * env_exp(n, decay_s)
