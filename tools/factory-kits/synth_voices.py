import numpy as np
from scipy import signal

from audio_dsp import (
    SR, bp, biquad, chorus, env_attack_decay, env_exp, hp, ladder, lp, midi_hz, noise, poly_blep_saw,
    poly_blep_square, reverb, saturate, seconds, sweep_phase, swept_svf, time_axis,
)

TR808_METAL_HZ = (205.3, 304.4, 369.6, 522.7, 540.0, 800.0)


def trigger_pulse(n, width_s=0.001):
    pulse = np.zeros(n)
    width = max(seconds(width_s), 2)
    pulse[:width] = np.sin(np.pi * np.arange(width) / width)
    return pulse


def resonator(x, freq_hz, decay_s):
    r = np.exp(-1.0 / (decay_s * SR))
    theta = 2 * np.pi * freq_hz / SR
    return signal.lfilter([1.0 - r], [1.0, -2 * r * np.cos(theta), r * r], x)


def bridged_t(length_s, freq_hz, decay_s, width_s=0.001):
    n = seconds(length_s)
    out = resonator(trigger_pulse(n, width_s), freq_hz, decay_s)
    return out / (np.max(np.abs(out)) + 1e-12)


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


def analog_bass_drum(length_s, freq_hz, decay_s, bend=0.12, bend_s=0.012, tone_hz=2200.0, click=0.35, drive=1.25):
    n = seconds(length_s)
    t = time_axis(n)
    freq = freq_hz * (1 + bend * np.exp(-t / bend_s))
    body = np.sin(sweep_phase(freq)) * (1 - np.exp(-t / 0.0006)) * env_exp(n, decay_s)
    tick = lp(trigger_pulse(n, 0.0007), tone_hz, 2)
    tick = tick / (np.max(np.abs(tick)) + 1e-12)
    return saturate(body + click * tick, drive)


def drum_machine_kick(length_s, freq_hz, decay_s, sweep_hz=150.0, sweep_s=0.037, click=0.35, click_decay_s=0.016, drive=1.6, seed=21):
    n = seconds(length_s)
    t = time_axis(n)
    freq = freq_hz + sweep_hz * np.exp(-((t / sweep_s) ** 2))
    phase = sweep_phase(freq)
    triangle = 2 / np.pi * np.arcsin(np.sin(phase))
    body = (0.7 * np.sin(phase) + 0.3 * triangle) * (1 - np.exp(-t / 0.0004)) * env_exp(n, decay_s, 0.03)
    hiss = lp(hp(noise(n, seed), 1000.0, 2), 12000.0, 2)
    snap = hiss * env_exp(n, click_decay_s) / (np.max(np.abs(hiss)) + 1e-12) + lp(trigger_pulse(n, 0.0004), 5000.0, 1) * 2.0
    out = saturate(body + click * snap, drive)
    return hp(out, 22.0, 2)


def unit(x):
    return x / (np.max(np.abs(x)) + 1e-12)


def drum_machine_rim(length_s=0.2, seed=28):
    n = seconds(length_s)
    excite = trigger_pulse(n, 0.00025)
    tones = 0.5 * unit(resonator(excite, 1553.0, 0.015)) + unit(resonator(excite, 8040.0, 0.025))
    metal = sum(unit(resonator(excite, hz, 0.02)) for hz in (3817.0, 4024.0, 5451.0, 5806.0, 6223.0, 7157.0, 7424.0, 9216.0, 11100.0))
    hiss = hp(noise(n, seed), 300.0, 2) * env_exp(n, 0.012)
    out = unit(tones) + 1.6 * unit(metal) + 0.7 * unit(hiss)
    return saturate(hp(out, 250.0, 2), 1.4)


def drum_machine_snare(length_s, tone_hz=185.0, tone_decay_s=0.07, snappy_decay_s=0.17, snappy=0.8, tone=0.7, noise_low_hz=1100.0, drive=1.5, seed=22):
    n = seconds(length_s)
    t = time_axis(n)
    bend = 1 + 0.22 * np.exp(-t / 0.009)
    low = 2 / np.pi * np.arcsin(np.sin(sweep_phase(tone_hz * bend))) * env_exp(n, tone_decay_s)
    high = 2 / np.pi * np.arcsin(np.sin(sweep_phase(tone_hz * 1.78 * bend))) * env_exp(n, tone_decay_s * 0.7)
    body = low + 0.55 * high
    hiss = noise(n, seed)
    wires = lp(hp(hiss, noise_low_hz, 2), 10500.0, 2) * env_attack_decay(n, 0.0005, snappy_decay_s)
    crack = bp(hiss, 2500.0, 7500.0, 2) * env_exp(n, 0.004)
    return saturate(tone * body + snappy * (wires + 0.6 * crack), drive)


def analog_clap(length_s, bursts=4, spacing_s=0.0105, burst_decay_s=0.0045, tail_decay_s=0.13, center_hz=1150.0, q=1.2, seed=3, room_s=0.4, room_wet=0.22):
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
    body = biquad(source, "bp", center_hz, q) * 2.2 + hp(source, 3200.0, 2) * 0.3
    dry = saturate(body * env, 1.5)
    return reverb(dry, room_s, 0.004, room_wet, 400.0, 9000.0, seed)


def metallic_bank(n, scale=1.0):
    return sum(poly_blep_square(np.full(n, hz * scale), n, 0.13 * i) for i, hz in enumerate(TR808_METAL_HZ))


def analog_hat(length_s, decay_s, scale=1.0, tone_hz=8200.0, attack_s=0.0003, noise_mix=0.2, seed=24):
    n = seconds(length_s)
    metal = metallic_bank(n, scale)
    metal = biquad(metal, "bp", 3440.0 * scale, 3.0) * 0.6 + biquad(metal, "bp", 7100.0 * scale, 3.0)
    source = metal / (np.max(np.abs(metal)) + 1e-12) + noise_mix * hp(noise(n, seed), 7000.0, 2)
    shaped = hp(source, 6200.0, 4) * env_attack_decay(n, attack_s, decay_s)
    return lp(shaped, 15000.0, 2) + 0.15 * biquad(shaped, "peak", tone_hz, 1.0, 3.0)


def analog_rim(length_s=0.12):
    n = seconds(length_s)
    out = bridged_t(length_s, 1667.0, 0.007, 0.0004) + 0.6 * bridged_t(length_s, 455.0, 0.011, 0.0004)
    return saturate(hp(out, 420.0, 2), 1.6)


def analog_clave(length_s=0.18, freq_hz=2480.0):
    return saturate(bridged_t(length_s, freq_hz, 0.028, 0.0003), 1.2)


def analog_tom(length_s, freq_hz, decay_s, bend=0.18, bend_s=0.025, noise_level=0.08, seed=25):
    n = seconds(length_s)
    t = time_axis(n)
    freq = freq_hz * (1 + bend * np.exp(-t / bend_s))
    body = np.sin(sweep_phase(freq)) * (1 - np.exp(-t / 0.0008)) * env_exp(n, decay_s)
    hiss = lp(noise(n, seed), 3500.0, 1) * env_exp(n, decay_s * 0.35) * noise_level
    return saturate(body + hiss, 1.3)


def analog_conga(length_s, freq_hz, decay_s=0.12):
    n = seconds(length_s)
    t = time_axis(n)
    freq = freq_hz * (1 + 0.08 * np.exp(-t / 0.006))
    body = np.sin(sweep_phase(freq)) * (1 - np.exp(-t / 0.0005)) * env_exp(n, decay_s)
    return saturate(body + 0.25 * bridged_t(length_s, freq_hz * 2.7, 0.01, 0.0004), 1.2)


def analog_bass(note, length_s, cutoff_start_hz=1400.0, cutoff_end_hz=260.0, cutoff_decay_s=0.11, resonance=0.25, decay_s=0.5, sustain=0.55, release_s=0.08, sub_level=0.5, drive=1.3):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    tone = poly_blep_saw(np.full(n, hz * 2 ** (3 / 1200)), n) * 0.6 + poly_blep_square(np.full(n, hz * 2 ** (-3 / 1200)), n, 0.25) * 0.4
    cutoff = cutoff_end_hz + (cutoff_start_hz - cutoff_end_hz) * np.exp(-t / cutoff_decay_s)
    filtered = ladder(tone, cutoff, resonance, 1.2)
    sub = np.sin(2 * np.pi * hz * t) * sub_level
    amp = (sustain + (1 - sustain) * np.exp(-t / decay_s)) * (1 - np.exp(-t / 0.002))
    release = np.clip((length_s - t) / release_s, 0.0, 1.0)
    return hp(saturate((filtered + sub) * amp * release, drive), 25.0, 2)


def tight_bass(note, length_s, cutoff_start_hz=2200.0, cutoff_end_hz=180.0, cutoff_decay_s=0.045, resonance=0.2, decay_s=0.09, drive=1.5):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    tone = poly_blep_saw(np.full(n, hz), n)
    cutoff = cutoff_end_hz + (cutoff_start_hz - cutoff_end_hz) * np.exp(-t / cutoff_decay_s)
    filtered = ladder(tone, cutoff, resonance, 1.3)
    sub = np.sin(2 * np.pi * hz * t)
    amp = env_exp(n, decay_s, 0.03) * (1 - np.exp(-t / 0.0015))
    return hp(saturate((filtered + 0.8 * sub) * amp, drive), 28.0, 2)


def analog_pad(note, length_s, cutoff_hz=1700.0, attack_s=0.09, seed=26):
    n = seconds(length_s)
    t = time_axis(n)
    hz = midi_hz(note)
    rng = np.random.default_rng(seed)
    voices = []
    for detune_cents in (-7.0, 0.0, 6.0):
        drift = 1 + 0.0006 * np.sin(2 * np.pi * rng.uniform(0.11, 0.23) * t + rng.uniform(0, 6.28))
        voices.append(poly_blep_saw(hz * 2 ** (detune_cents / 1200) * drift, n, rng.uniform(0, 1)))
    width = 0.5 + 0.38 * np.sin(2 * np.pi * 0.37 * t)
    phase = np.cumsum(np.full(n, hz * 2 ** (-12 / 1200)) / SR) % 1.0
    pulse = np.where(phase < width, 1.0, -1.0)
    tone = sum(voices) / 3 + 0.35 * lp(pulse, 6000.0, 1) + 0.3 * np.sin(2 * np.pi * hz / 2 * t)
    cutoff = cutoff_hz * (0.55 + 0.45 * (1 - np.exp(-t / 0.45))) * (1 + 0.06 * np.sin(2 * np.pi * 0.21 * t))
    filtered = swept_svf(tone, cutoff, 0.18, "lp")
    amp = (1 - np.exp(-t / attack_s)) * (0.82 + 0.18 * np.exp(-t / 1.6))
    wide = chorus(lp(filtered, 9000.0, 2) * amp, (0.43, 0.67), 0.0022, 0.011, 0.6)
    return reverb(hp(wide, 60.0, 2), 1.8, 0.02, 0.18, 300.0, 6000.0, seed)
