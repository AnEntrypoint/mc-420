import math

import numpy as np

import lesson

RATE = lesson.RATE
LONG, SHORT, SOFT, HARD, LOW, HIGH, PLAYED, TAIL = range(8)
HOLD = {LONG: 3.0, SHORT: 0.12, SOFT: 0.5, HARD: 0.5, LOW: 1.0, HIGH: 1.0, TAIL: 0.5}
LASTS = {LONG: 4.0, SHORT: 1.0, SOFT: 0.8, HARD: 0.8, LOW: 1.3, HIGH: 1.3, TAIL: 13.5}
LONGEST_TAIL = 12.0
FLOOR = 1e-9


def db(x):
    return 20.0 * math.log10(max(float(x), FLOOR))


def rms(x):
    return math.sqrt(float(np.mean(x * x))) if len(x) else 0.0


def hz(key):
    return 440.0 * 2.0 ** ((key - 69) / 12.0)


def seconds_of(phrase):
    return [(at * 60.0 / phrase.tempo, length * 60.0 / phrase.tempo - 0.001, key, strength) for at, length, key, strength in phrase.notes]


def clips_of(sound, phrase):
    notes = seconds_of(phrase)
    middle = notes[0][2]
    low, high = sound.keys

    def one(which, key, strength):
        return LASTS[which], [(0.0, HOLD[which], key, strength)]

    ends = max(at + length for at, length, _, _ in notes)
    return [one(LONG, middle, 100), one(SHORT, middle, 100), one(SOFT, middle, 40), one(HARD, middle, 120),
            one(LOW, low, 100), one(HIGH, high, 100), (ends + 1.0, notes), one(TAIL, middle, 110)]


def envelope(x, window=240):
    n = len(x) // window
    return np.sqrt((x[:n * window].reshape(n, window) ** 2).mean(axis=1) + FLOOR ** 2)


def spectra(x, size=2048, hop=480, padded=8192):
    count = max(1, (len(x) - size) // hop + 1)
    w = np.hanning(size)
    at = np.arange(count)[:, None] * hop + np.arange(size)[None, :]
    if len(x) < size:
        x = np.pad(x, (0, size - len(x)))
        at = np.arange(size)[None, :]
    return np.abs(np.fft.rfft(x[at] * w, padded, axis=1)) * 4.0 / size, np.fft.rfftfreq(padded, 1.0 / RATE)


def centres_of(s, f):
    p = np.where((s > s.max(axis=1, keepdims=True) * 1e-3) & (f > 25.0), s, 0.0)
    return (p @ f) / (p.sum(axis=1) + 1e-30)


def spread_st(values):
    if len(values) < 3:
        return 0.0
    lo, hi = np.percentile(values, [0.4, 99.6])
    return 12.0 * math.log2(max(hi, 1.0) / max(lo, 1.0))


_BANDS = None


def bands():
    global _BANDS
    if _BANDS is None:
        f = np.fft.rfftfreq(8192, 1.0 / RATE)
        edges = np.geomspace(40.0, 16000.0, 33)
        _BANDS = np.stack([((f >= a) & (f < b)).astype(float) for a, b in zip(edges[:-1], edges[1:])])
        for k, row in enumerate(_BANDS):
            if row.sum() == 0:
                row[int(np.argmin(np.abs(f - math.sqrt(edges[k] * edges[k + 1]))))] = 1.0
    return _BANDS


def colour(x):
    s, _ = spectra(x)
    p = (s ** 2) @ bands().T
    return p


def tone(x):
    p = colour(x).mean(axis=0)
    d = 10.0 * np.log10(p / (p.sum() + 1e-30) + 1e-6)
    return d


SLICES = (0.0, 0.03, 0.08, 0.16, 0.3, 0.6, 1.0, 1.7, 2.4, 3.0, 3.3, 3.9)


def print_of(clips):
    parts = []
    for x, slices in ((clips[0], SLICES), (clips[1], SLICES[:7]), (clips[2], SLICES[:7])):
        p = colour(x)
        times = np.arange(len(p)) * 0.01
        loudest = p.sum(axis=1).max() + 1e-30
        for a, b in zip(slices[:-1], slices[1:]):
            m = (times >= a) & (times < b)
            if not m.any():
                m = np.array([np.argmin(np.abs(times - a)) == k for k in range(len(p))])
            parts.append(np.maximum(10.0 * np.log10(p[m].mean(axis=0) / loudest + 1e-12), -50.0))
    return np.concatenate(parts)


PRINT_CLIPS = [(4.0, [(0.0, 3.0, 48, 100)]), (1.1, [(0.0, 0.15, 60, 120)]), (1.1, [(0.0, 0.15, 36, 60)])]


def tones(x):
    p = colour(x)
    n = len(p) // 8
    p = p[:n * 8].reshape(n, 8, -1).mean(axis=1)
    return np.maximum(10.0 * np.log10(p / (p.sum(axis=1).max() + 1e-30) + 1e-12), -50.0)


def loudest_400(x):
    p = np.concatenate([[0.0], np.cumsum(x * x)])
    n = int(0.4 * RATE)
    if len(x) <= n:
        return db(rms(x))
    return 10.0 * math.log10(max(float((p[n:] - p[:-n]).max()) / n, 1e-18))


def click_after(x, release):
    y = np.convolve(x, [0.25, -0.5, 0.25], "same")
    frame = 48
    n = len(y) // frame
    e = np.abs(y[:n * frame].reshape(n, frame)).max(axis=1)
    first = int(release * RATE) // frame - 1
    worst = 0.0
    for k in range(max(first, 62), min(n - 13, first + 300)):
        if e[k] < 10.0 ** (-50.0 / 20.0):
            continue
        around = max(e[k - 62:k - 2].max(), e[k + 3:k + 13].max(), 1e-7)
        worst = max(worst, db(e[k] / around))
    return worst


def main_tone(x, at, length=0.03, least=25.0):
    size = int(length * RATE)
    a = int(at * RATE)
    part = x[a:a + size]
    if len(part) < size:
        part = np.pad(part, (0, size - len(part)))
    s = np.abs(np.fft.rfft(part * np.hanning(size), 65536))
    f = np.fft.rfftfreq(65536, 1.0 / RATE)
    s[f < least] = 0.0
    return float(f[int(np.argmax(s))])


def partials(x, f0, count=6):
    part = x[int(0.02 * RATE):int(0.7 * RATE)]
    s = np.abs(np.fft.rfft(part * np.hanning(len(part)), 131072))
    f = np.fft.rfftfreq(131072, 1.0 / RATE)
    s[(f < 0.4 * f0) | (f > 12000.0)] = 0.0
    top = s.max()
    found = []
    while len(found) < count:
        k = int(np.argmax(s))
        if s[k] < top * 0.02 or s[k] <= 0.0:
            break
        found.append((f[k] / f0, db(s[k] / top)))
        s[(f > f[k] - 0.12 * f0) & (f < f[k] + 0.12 * f0)] = 0.0
    return sorted(found)


def apart_from_harmonics(x, f0):
    part = x[int(0.02 * RATE):int(0.7 * RATE)]
    s = np.abs(np.fft.rfft(part * np.hanning(len(part)), 131072)) ** 2
    f = np.fft.rfftfreq(131072, 1.0 / RATE)
    m = f > 0.4 * f0
    ratio = f / f0
    off = np.abs(ratio - np.round(ratio)) * f0
    near = (off < max(8.0, 0.06 * f0)) & (np.round(ratio) >= 1)
    return float(s[m & ~near].sum() / (s[m].sum() + 1e-30))


def ground(x, f0):
    p = np.abs(np.fft.rfft(x[:RATE // 2] * np.hanning(min(len(x), RATE // 2)))) ** 2
    f = np.fft.rfftfreq(min(len(x), RATE // 2), 1.0 / RATE)
    return 10.0 * math.log10(p[(f > 0.8 * f0) & (f < 1.2 * f0)].sum() / (p[f > 20.0].sum() + 1e-30) + 1e-9)


def measure(sound, phrase, clips):
    r = {}
    key = phrase.notes[0][2]
    f0 = hz(key)
    long_ = clips[LONG]
    held = long_[:int(HOLD[LONG] * RATE)]
    e = envelope(held)
    top = e.max()
    at_top = int(np.argmax(e))
    r["attack_ms"] = 5.0 * float(np.argmax(e >= 0.8 * top))
    below = np.nonzero(e[at_top:] < 0.1 * top)[0]
    r["drop_ms"] = 5.0 * float(below[0]) if len(below) else 3000.0
    r["stays_db"] = db(rms(held[int(2.5 * RATE):]) / top)
    after = envelope(clips[TAIL])
    loud = np.nonzero(after > after.max() * 0.001)[0]
    r["tail_s"] = max(0.0, 0.005 * float(loud[-1]) - HOLD[TAIL]) if len(loud) else 0.0
    s, f = spectra(held)
    power = (s ** 2).sum(axis=1)
    centres = centres_of(s, f)
    active = power > power.max() * 1e-4
    r["bright_start"] = float(centres[0])
    r["bright_early"] = float(np.mean(centres[8:14]))
    r["bright_late"] = float(np.mean(centres[90:110]))
    r["bright_end"] = float(np.mean(centres[-30:-8]))
    r["bright_move"] = spread_st(centres[active])
    above = f > max(1.45 * f0, 120.0)
    ring = f[above][np.argmax(s[:, above], axis=1)]
    r["ring_hz"] = float(np.median(ring[active]))
    r["ring_move"] = spread_st(ring[active])
    shares = []
    for row, where in zip(s[active], ring[active]):
        near = (f > where / 1.13) & (f < where * 1.13)
        shares.append((row[near] ** 2).sum() / ((row[above] ** 2).sum() + 1e-30))
    r["ring_share"] = float(np.median(shares)) if shares else 0.0
    r["tone_start"] = main_tone(held, 0.002)
    r["tone_50ms"] = main_tone(held, 0.05)
    r["tone_200ms"] = main_tone(held, 0.2, 0.05)
    r["tone_late"] = main_tone(held, 1.5, 0.1)
    r["tone_end"] = main_tone(held, 2.8, 0.1)
    mains = f[np.argmax(np.where(f > 25.0, s, 0.0), axis=1)]
    r["tone_move"] = spread_st(mains[active])
    r["off_harmonic"] = apart_from_harmonics(held, f0)
    mean = (s[active] ** 2).mean(axis=0) + 1e-20
    m = (f > 100.0) & (f < 10000.0)
    r["noisy"] = float(np.exp(np.mean(np.log(mean[m]))) / np.mean(mean[m]))
    r["ground_db"] = 10.0 * math.log10(float(mean[(f > 0.7 * f0) & (f < 1.4 * f0)].sum() / mean.sum()) + 1e-9)
    r["under_db"] = 10.0 * math.log10(float(mean[(f > 0.3 * f0) & (f < 0.7 * f0)].sum() / mean.sum()) + 1e-9)
    r["low_db"] = 10.0 * math.log10(float(mean[f < 150.0].sum() / mean.sum()) + 1e-9)
    steady = 20.0 * np.log10(e[60:560] + 1e-7)
    r["level_move"] = float(np.percentile(steady, 95) - np.percentile(steady, 10))

    def beat(track):
        track = track - np.convolve(np.pad(track, 100, "edge"), np.ones(201) / 201.0, "valid")[:len(track)]
        a = np.abs(np.fft.rfft(track * np.hanning(len(track)), 4096))
        rates = np.fft.rfftfreq(4096, 0.01)
        ok = (rates > 0.4) & (rates < 40.0)
        return float(rates[ok][np.argmax(a[ok])])

    r["level_hz"] = beat(20.0 * np.log10(envelope(held, 480)[20:] + 1e-5))
    r["bright_hz"] = beat(np.log2(np.maximum(centres[20:], 20.0)))
    steps = np.abs(np.diff(np.maximum(10.0 * np.log10(colour(held)[20:] + 1e-12), -70.0), axis=0)).mean(axis=1)
    r["step_hz"] = beat(steps)
    soft, hard = clips[SOFT], clips[HARD]
    loud_bands = np.maximum(tone(soft), tone(hard)) > -45.0
    r["strength_tone"] = float(np.sqrt(np.mean((tone(soft) - tone(hard))[loud_bands] ** 2)))
    r["soft_ground_db"], r["hard_ground_db"] = (ground(x, f0) for x in (soft, hard))
    r["strength_db"] = db(rms(hard)) - db(rms(soft))
    played = clips[PLAYED]
    r["level"] = loudest_400(played)
    r["peak"] = max(db(np.abs(c).max()) for c in clips)
    r["quietest"] = min(db(np.abs(c).max()) for c in clips)
    r["dc"] = max(db(abs(float(np.mean(c)))) for c in clips)
    r["click"] = 0.0 if sound.clicks else max(click_after(clips[which], HOLD[which]) for which in (LONG, SHORT, SOFT, HARD, LOW, HIGH))
    r["low_key"] = db(np.abs(clips[LOW]).max())
    r["high_key"] = db(np.abs(clips[HIGH]).max())
    r["finite"] = all(np.isfinite(c).all() for c in clips)
    r["partials"] = " ".join("%.2f" % ratio for ratio, _ in partials(held, f0))
    return r


def far(a, b):
    return float(np.sqrt(np.mean((a - b) ** 2)))
