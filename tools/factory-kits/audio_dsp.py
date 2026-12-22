import math
from fractions import Fraction

import numpy as np
import soundfile as sf
from scipy import signal

SR = 48000


def seconds(n):
    return int(round(n * SR))


def time_axis(length):
    return np.arange(length) / SR


def load_mono(path, channel_weights=None):
    data, rate = sf.read(path, dtype="float64", always_2d=True)
    if channel_weights is None:
        mono = data.mean(axis=1)
    else:
        mono = data @ np.asarray(channel_weights, dtype="float64")
    if rate != SR:
        ratio = Fraction(SR, rate).limit_denominator(2000)
        mono = signal.resample_poly(mono, ratio.numerator, ratio.denominator)
    return mono


def pad_to(x, length):
    if len(x) >= length:
        return x[:length]
    return np.concatenate([x, np.zeros(length - len(x))])


def mix(*layers):
    length = max(len(layer) for layer, _ in layers)
    out = np.zeros(length)
    for layer, gain in layers:
        out[: len(layer)] += layer * gain
    return out


def delayed(x, delay_s):
    return np.concatenate([np.zeros(seconds(delay_s)), x])


def rbj(kind, freq, q=0.7071, gain_db=0.0):
    freq = min(max(freq, 5.0), SR * 0.49)
    w0 = 2 * math.pi * freq / SR
    cos_w0 = math.cos(w0)
    alpha = math.sin(w0) / (2 * q)
    amp = 10 ** (gain_db / 40)
    if kind == "lp":
        b = [(1 - cos_w0) / 2, 1 - cos_w0, (1 - cos_w0) / 2]
        a = [1 + alpha, -2 * cos_w0, 1 - alpha]
    elif kind == "hp":
        b = [(1 + cos_w0) / 2, -(1 + cos_w0), (1 + cos_w0) / 2]
        a = [1 + alpha, -2 * cos_w0, 1 - alpha]
    elif kind == "bp":
        b = [alpha, 0, -alpha]
        a = [1 + alpha, -2 * cos_w0, 1 - alpha]
    elif kind == "peak":
        b = [1 + alpha * amp, -2 * cos_w0, 1 - alpha * amp]
        a = [1 + alpha / amp, -2 * cos_w0, 1 - alpha / amp]
    elif kind == "lowshelf":
        sq = 2 * math.sqrt(amp) * alpha
        b = [amp * ((amp + 1) - (amp - 1) * cos_w0 + sq), 2 * amp * ((amp - 1) - (amp + 1) * cos_w0), amp * ((amp + 1) - (amp - 1) * cos_w0 - sq)]
        a = [(amp + 1) + (amp - 1) * cos_w0 + sq, -2 * ((amp - 1) + (amp + 1) * cos_w0), (amp + 1) + (amp - 1) * cos_w0 - sq]
    elif kind == "highshelf":
        sq = 2 * math.sqrt(amp) * alpha
        b = [amp * ((amp + 1) + (amp - 1) * cos_w0 + sq), -2 * amp * ((amp - 1) + (amp + 1) * cos_w0), amp * ((amp + 1) + (amp - 1) * cos_w0 - sq)]
        a = [(amp + 1) - (amp - 1) * cos_w0 + sq, 2 * ((amp - 1) - (amp + 1) * cos_w0), (amp + 1) - (amp - 1) * cos_w0 - sq]
    else:
        raise ValueError(kind)
    return np.array(b) / a[0], np.array(a) / a[0]


def biquad(x, kind, freq, q=0.7071, gain_db=0.0):
    b, a = rbj(kind, freq, q, gain_db)
    return signal.lfilter(b, a, x)


def hp(x, freq, order=2):
    sos = signal.butter(order, freq, "highpass", fs=SR, output="sos")
    return signal.sosfilt(sos, x)


def lp(x, freq, order=2):
    sos = signal.butter(order, min(freq, SR * 0.49), "lowpass", fs=SR, output="sos")
    return signal.sosfilt(sos, x)


def bp(x, low, high, order=2):
    sos = signal.butter(order, [low, min(high, SR * 0.49)], "bandpass", fs=SR, output="sos")
    return signal.sosfilt(sos, x)


def eq(x, *bands):
    for kind, freq, gain_db, q in bands:
        x = biquad(x, kind, freq, q, gain_db)
    return x


def swept_svf(x, cutoff_hz, resonance=0.5, mode="lp"):
    cutoff_hz = np.broadcast_to(np.asarray(cutoff_hz, dtype="float64"), x.shape)
    g = np.tan(np.pi * np.clip(cutoff_hz, 10.0, SR * 0.45) / SR)
    k = 2.0 - 2.0 * np.clip(resonance, 0.0, 0.985)
    a1 = 1.0 / (1.0 + g * (g + k))
    a2 = g * a1
    a3 = g * a2
    ic1 = 0.0
    ic2 = 0.0
    out = np.empty_like(x)
    for n in range(len(x)):
        v3 = x[n] - ic2
        v1 = a1[n] * ic1 + a2[n] * v3
        v2 = ic2 + a2[n] * ic1 + a3[n] * v3
        ic1 = 2 * v1 - ic1
        ic2 = 2 * v2 - ic2
        if mode == "lp":
            out[n] = v2
        elif mode == "bp":
            out[n] = v1
        else:
            out[n] = x[n] - k * v1 - v2
    return out


def ladder(x, cutoff_hz, resonance=0.6, drive=1.5):
    cutoff_hz = np.broadcast_to(np.asarray(cutoff_hz, dtype="float64"), x.shape)
    g = 1.0 - np.exp(-2 * np.pi * np.clip(cutoff_hz, 10.0, SR * 0.4) / SR)
    s1 = s2 = s3 = s4 = 0.0
    k = 4.0 * resonance
    out = np.empty_like(x)
    for n in range(len(x)):
        u = math.tanh(drive * (x[n] - k * s4))
        gn = g[n]
        s1 += gn * (u - s1)
        s2 += gn * (math.tanh(s1) - s2)
        s3 += gn * (math.tanh(s2) - s3)
        s4 += gn * (math.tanh(s3) - s4)
        out[n] = s4
    return out


def saturate(x, drive=2.0, asymmetry=0.0):
    shaped = np.tanh(drive * (x + asymmetry)) - math.tanh(drive * asymmetry)
    return shaped / max(math.tanh(drive), 1e-9)


def bitcrush(x, bits=12, rate=26040.0, wet=1.0):
    step = SR / rate
    held_index = (np.floor(np.arange(len(x)) / step) * step).astype(int)
    held = x[np.clip(held_index, 0, len(x) - 1)]
    levels = 2 ** (bits - 1)
    crushed = np.round(held * levels) / levels
    return (1 - wet) * x + wet * crushed


def sp1200(x, wet=1.0):
    peak = np.max(np.abs(x)) or 1.0
    crushed = bitcrush(lp(x / peak, 13000.0, 2), 12, 26040.0) * peak
    crushed = lp(crushed, 11500.0, 4)
    return (1 - wet) * x + wet * crushed


def env_exp(length, decay_s, hold_s=0.0):
    t = time_axis(length)
    env = np.exp(-np.maximum(t - hold_s, 0.0) / max(decay_s, 1e-6))
    return env


def env_attack_decay(length, attack_s, decay_s):
    t = time_axis(length)
    attack = np.clip(t / max(attack_s, 1e-6), 0.0, 1.0)
    return attack * np.exp(-np.maximum(t - attack_s, 0.0) / max(decay_s, 1e-6))


def sweep_phase(freq_hz):
    return 2 * np.pi * np.cumsum(freq_hz) / SR


def noise(length, seed):
    return np.random.default_rng(seed).standard_normal(length)


def poly_blep_saw(freq_hz, length, phase0=0.0):
    freq = np.broadcast_to(np.asarray(freq_hz, dtype="float64"), (length,))
    dt = freq / SR
    phase = (phase0 + np.cumsum(dt)) % 1.0
    out = 2.0 * phase - 1.0
    wrap = phase < dt
    t = phase[wrap] / dt[wrap]
    out[wrap] -= t + t - t * t - 1.0
    near_end = phase > 1.0 - dt
    t = (phase[near_end] - 1.0) / dt[near_end]
    out[near_end] -= t * t + t + t + 1.0
    return out


def poly_blep_square(freq_hz, length, phase0=0.0):
    return 0.5 * (poly_blep_saw(freq_hz, length, phase0) - poly_blep_saw(freq_hz, length, (phase0 + 0.5) % 1.0))


def midi_hz(note):
    return 440.0 * 2 ** ((note - 69) / 12)


def repitch(x, semitones):
    ratio = Fraction(2 ** (-semitones / 12)).limit_denominator(1000)
    return signal.resample_poly(x, ratio.numerator, ratio.denominator)


def reverb(x, decay_s=1.2, predelay_s=0.01, wet=0.25, low_cut=250.0, high_cut=7000.0, seed=7, width_s=None):
    tail_len = seconds(decay_s * 1.1)
    t = time_axis(tail_len)
    rng = np.random.default_rng(seed)
    ir = rng.standard_normal(tail_len) * np.exp(-6.91 * t / decay_s)
    ir *= 1 - np.exp(-t / 0.004)
    ir = lp(hp(ir, low_cut, 2), high_cut, 2)
    ir /= np.sqrt(np.sum(ir ** 2)) + 1e-12
    ir = np.concatenate([np.zeros(seconds(predelay_s)), ir])
    wet_signal = signal.fftconvolve(x, ir)
    dry = pad_to(x, len(wet_signal))
    dry_rms = np.sqrt(np.mean(x ** 2)) + 1e-12
    wet_rms = np.sqrt(np.mean(wet_signal[: len(x)] ** 2)) + 1e-12
    return dry + wet * wet_signal * (dry_rms / wet_rms)


def transient_boost(x, amount_db=4.0, fast_s=0.0008, slow_s=0.02):
    rect = np.abs(x)
    fast = signal.lfilter([1 - math.exp(-1 / (fast_s * SR))], [1, -math.exp(-1 / (fast_s * SR))], rect)
    slow = signal.lfilter([1 - math.exp(-1 / (slow_s * SR))], [1, -math.exp(-1 / (slow_s * SR))], rect)
    ratio = np.clip((fast + 1e-9) / (slow + 1e-9), 1.0, 8.0)
    gain_db = amount_db * np.log10(ratio) / math.log10(8.0)
    return x * 10 ** (gain_db / 20)


def compress(x, threshold_db=-18.0, ratio=4.0, attack_s=0.005, release_s=0.08, makeup_db=0.0):
    rect = np.abs(x) + 1e-12
    level_db = 20 * np.log10(rect)
    a_att = math.exp(-1 / (attack_s * SR))
    a_rel = math.exp(-1 / (release_s * SR))
    env = np.empty_like(level_db)
    state = -120.0
    for n, value in enumerate(level_db):
        coeff = a_att if value > state else a_rel
        state = coeff * state + (1 - coeff) * value
        env[n] = state
    over = np.maximum(env - threshold_db, 0.0)
    gain_db = -over * (1 - 1 / ratio) + makeup_db
    return x * 10 ** (gain_db / 20)


def k_weight(x):
    b1 = [1.53512485958697, -2.69169618940638, 1.19839281085285]
    a1 = [1.0, -1.69065929318241, 0.73248077421585]
    b2 = [1.0, -2.0, 1.0]
    a2 = [1.0, -1.99004745483398, 0.99007225036621]
    return signal.lfilter(b2, a2, signal.lfilter(b1, a1, x))


def peak_loudness(x, window_s=0.1):
    weighted = k_weight(x)
    window = seconds(window_s)
    if len(weighted) < window:
        weighted = pad_to(weighted, window)
    running = np.concatenate([[0.0], np.cumsum(weighted ** 2)])
    power = (running[window:] - running[:-window]) / window
    return -0.691 + 10 * math.log10(float(np.max(power)) + 1e-12)


def peak_dbfs(x):
    return 20 * math.log10(float(np.max(np.abs(x))) + 1e-12)


def onset_index(x, threshold_db=-36.0, backoff_s=0.0006):
    level = np.max(np.abs(x)) + 1e-12
    above = np.nonzero(np.abs(x) >= level * 10 ** (threshold_db / 20))[0]
    first = int(above[0]) if len(above) else 0
    start = first
    floor = level * 10 ** ((threshold_db - 12) / 20)
    limit = max(0, first - seconds(backoff_s))
    while start > limit and np.abs(x[start - 1]) > floor:
        start -= 1
    return start


def tail_index(x, floor_db=-54.0, window_s=0.01):
    window = max(seconds(window_s), 1)
    power = np.convolve(x ** 2, np.ones(window) / window, mode="same")
    level = np.max(power) + 1e-18
    above = np.nonzero(power >= level * 10 ** (floor_db / 10))[0]
    return int(above[-1]) + window if len(above) else len(x)


def fade_in(x, fade_s):
    n = min(seconds(fade_s), len(x))
    if n > 0:
        x = x.copy()
        x[:n] *= np.sin(0.5 * np.pi * np.arange(n) / n) ** 2
    return x


def fade_out(x, fade_s):
    n = min(max(seconds(fade_s), 1), len(x))
    x = x.copy()
    x[-n:] *= np.cos(0.5 * np.pi * np.arange(1, n + 1) / n) ** 2
    return x


def shape_hit(x, max_s, floor_db=-54.0, onset_db=-36.0, fade_s=None, fade_fraction=0.18, min_fade_s=0.006, max_fade_s=0.25, lead_fade_s=0.0002):
    x = np.asarray(x, dtype="float64")
    start = onset_index(x, onset_db)
    x = x[start:]
    end = min(tail_index(x, floor_db), len(x), seconds(max_s))
    x = x[:end]
    fade = fade_s if fade_s is not None else min(max(len(x) / SR * fade_fraction, min_fade_s), max_fade_s)
    return fade_out(fade_in(x, lead_fade_s), fade)


def to_int16(x):
    return np.clip(np.round(x * 32767.0), -32768, 32767).astype(np.int16)


def write_wav(path, x):
    sf.write(path, to_int16(x), SR, subtype="PCM_16")


def read_wav(path):
    data, rate = sf.read(path, dtype="float64", always_2d=True)
    if rate != SR:
        raise ValueError("{} is {} Hz".format(path, rate))
    return data[:, 0]


def measured_pitch_hz(x, guess_hz, start_s=0.08, length_s=0.5, search_semitones=2.0):
    segment = x[seconds(start_s): seconds(start_s + length_s)]
    segment = segment * np.hanning(len(segment))
    size = 1 << int(np.ceil(np.log2(len(segment) * 8)))
    spectrum = np.abs(np.fft.rfft(segment, size))
    freqs = np.fft.rfftfreq(size, 1 / SR)
    low, high = guess_hz * 2 ** (-search_semitones / 12), guess_hz * 2 ** (search_semitones / 12)
    band = np.nonzero((freqs >= low) & (freqs <= high))[0]
    peak = band[int(np.argmax(spectrum[band]))]
    a, b, c = np.log(spectrum[peak - 1: peak + 2] + 1e-20)
    offset = 0.5 * (a - c) / (a - 2 * b + c)
    return float(freqs[peak] + offset * (freqs[1] - freqs[0]))


def retune(x, target_hz, guess_hz, start_s=0.08, length_s=0.5):
    return repitch(x, 12 * np.log2(target_hz / measured_pitch_hz(x, guess_hz, start_s, length_s)))


def harmonic_coefficients(x, start, length, f0_hz, count):
    t = np.arange(start, start + length) / SR
    phase = 2 * np.pi * np.outer(t, f0_hz * np.arange(1, count + 1))
    basis = np.hstack([np.cos(phase), np.sin(phase)])
    coef, residual, _, _ = np.linalg.lstsq(basis, x[start:start + length], rcond=None)
    error = float(residual[0]) if len(residual) else float(np.sum((basis @ coef - x[start:start + length]) ** 2))
    return coef[:count] - 1j * coef[count:], error


def extend_note(x, f0_hz, total_s, fit_s=0.08, gap_s=0.4, margin_s=0.01, crossfade_s=0.04, max_harmonics=40):
    total = seconds(total_s)
    if len(x) >= total:
        return x[:total]
    fit = seconds(fit_s)
    late = len(x) - seconds(margin_s) - fit
    early = late - seconds(gap_s)
    count = max(1, min(max_harmonics, int(0.45 * SR / f0_hz)))
    candidates = f0_hz * (1 + np.linspace(-0.006, 0.006, 61))
    f0 = min(candidates, key=lambda f: harmonic_coefficients(x, late, fit, f, count)[1])
    late_coef, _ = harmonic_coefficients(x, late, fit, f0, count)
    early_coef, _ = harmonic_coefficients(x, early, fit, f0, count)
    ratio = np.abs(early_coef) / (np.abs(late_coef) + 1e-12)
    tau = np.clip(np.where(ratio > 1.0001, gap_s / np.log(np.maximum(ratio, 1.0001)), 8.0), 0.03, 8.0)
    t = np.arange(late, total) / SR
    t_ref = (late + fit / 2) / SR
    omega = 2 * np.pi * f0 * np.arange(1, count + 1)
    synth = np.real(np.exp(-np.outer(t - t_ref, 1 / tau)) * np.exp(1j * np.outer(t, omega)) @ late_coef)
    fade = seconds(crossfade_s)
    blend_start = late + (fit - fade) // 2
    ramp = np.linspace(0.0, 1.0, fade)
    offset = blend_start - late
    blended = x[blend_start:blend_start + fade] * (1 - ramp) + synth[offset:offset + fade] * ramp
    return np.concatenate([x[:blend_start], blended, synth[offset + fade:]])


def chorus(x, rates_hz=(0.43, 0.71), depth_s=0.0018, base_s=0.009, wet=0.5):
    n = len(x)
    t = time_axis(n)
    index = np.arange(n)
    out = x * (1 - wet * 0.5)
    for i, rate in enumerate(rates_hz):
        delay = (base_s + depth_s * np.sin(2 * np.pi * rate * t + i * 1.9)) * SR
        out = out + wet / len(rates_hz) * np.interp(index - delay, index, x, left=0.0)
    return out


def decay_gate(x, hold_s, decay_s):
    n = len(x)
    t = time_axis(n)
    return x * np.where(t < hold_s, 1.0, np.exp(-(t - hold_s) / decay_s))
