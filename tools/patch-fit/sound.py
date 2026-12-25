import numpy as np

RATE = 48000
SIZES = ((1024, 256, 150.0, 16000.0, 3), (4096, 1024, 60.0, 14000.0, 6), (16384, 4096, 30.0, 5000.0, 12))
FLOOR_DB = 50.0
WEIGHTS = {'fine': 0.25, 'middle': 0.25, 'pitch': 0.2, 'envelope': 0.15, 'colour': 0.1, 'movement': 0.05}


def bands(size, low, high, per_octave):
    count = int(np.floor(np.log2(high / low) * per_octave))
    edges = low * 2 ** (np.arange(count + 1) / per_octave)
    hertz = np.fft.rfftfreq(size, 1 / RATE)
    table = np.zeros((count, len(hertz)), np.float32)
    for k, (a, b) in enumerate(zip(edges, edges[1:])):
        inside = (hertz >= a) & (hertz < b)
        if inside.any():
            table[k, inside] = 1.0
        else:
            table[k, np.argmin(np.abs(hertz - np.sqrt(a * b)))] = 1.0
    return table


TABLES = [(size, hop, np.hanning(size).astype(np.float32), bands(size, low, high, each)) for size, hop, low, high, each in SIZES]


def power(x, size, hop, window, table):
    x = np.concatenate([np.zeros(size // 2, np.float32), x.astype(np.float32), np.zeros(size, np.float32)])
    frames = np.lib.stride_tricks.sliding_window_view(x, size)[: len(x) - size - size // 2 + 1 : hop]
    spectrum = np.fft.rfft(frames * window, axis=1)
    return (spectrum.real ** 2 + spectrum.imag ** 2) @ table.T / float((window ** 2).sum()) * 2 / size


def clipped(p, top):
    db = 10 * np.log10(p + 1e-14)
    return np.maximum(db - top, -FLOOR_DB)


def heard(x):
    step = RATE // 200
    whole = x[: len(x) // step * step].reshape(-1, step)
    return {'spectra': [power(x, *table) for table in TABLES], 'steps': (whole ** 2).mean(1), 'energy': float((x ** 2).mean())}


def common_gain(wanted, found):
    a = np.array([w['energy'] for w in wanted]) + 1e-12
    b = np.array([f['energy'] for f in found]) + 1e-12
    return float(10 ** (np.mean(np.log10(a / b))))


def parts(wanted, found, gain):
    said = {}
    tops = [10 * np.log10(w['spectra'][1].max() + 1e-14) for w in wanted]
    loudest = max(tops)
    for name, nth in (('fine', 0), ('middle', 1), ('pitch', 2)):
        apart = []
        for w, f, top in zip(wanted, found, tops):
            a, b = clipped(w['spectra'][nth], top), clipped(f['spectra'][nth] * gain, top)
            matters = np.maximum(a, b) + FLOOR_DB
            apart.append(float((np.abs(a - b) * matters).sum() / max(1.0, matters.sum())))
        said[name] = float(np.mean(apart))
    apart, colour, movement = [], [], []
    for w, f in zip(wanted, found):
        top = 10 * np.log10(w['steps'].max() + 1e-14)
        apart.append(float(np.abs(clipped(w['steps'], top) - clipped(f['steps'] * gain, top)).mean()))
        a, b = clipped(w['spectra'][1], loudest), clipped(f['spectra'][1] * gain, loudest)
        live = 10 * np.log10(w['spectra'][1].sum(1) + 1e-14)
        live = live > live.max() - 25
        mean = lambda p: clipped(p[live].mean(0), loudest)
        colour.append(float(np.abs(mean(w['spectra'][1]) - mean(f['spectra'][1] * gain)).mean()))
        movement.append(float(np.abs(a[live].std(0) - b[live].std(0)).mean()))
    said['envelope'], said['colour'], said['movement'] = float(np.mean(apart)), float(np.mean(colour)), float(np.mean(movement))
    return said


def distance(wanted, found):
    said = parts(wanted, found, common_gain(wanted, found))
    return sum(WEIGHTS[name] * value for name, value in said.items()), said


def resampled(x, rate, to):
    count = round(len(x) * to / rate)
    spectrum = np.fft.rfft(x, axis=0)
    kept = np.zeros((count // 2 + 1,) + x.shape[1:], complex)
    n = min(len(kept), len(spectrum))
    kept[:n] = spectrum[:n]
    return np.fft.irfft(kept, count, axis=0) * count / len(x)


def saved(path, x, rate=RATE):
    import wave
    with wave.open(str(path), 'wb') as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes((np.clip(x, -1, 1) * 32767).astype('<i2').tobytes())
