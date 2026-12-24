import json
import pathlib
import sys
import wave

import numpy as np

RATE = 48000
BANDS = (20, 60, 120, 250, 500, 1000, 2000, 5000, 8000, 20000)


def read(path):
    with wave.open(str(path)) as w:
        raw = np.frombuffer(w.readframes(w.getnframes()), np.uint8).reshape(-1, 3).astype(np.int32)
    return ((raw[:, 0] | raw[:, 1] << 8 | raw[:, 2] << 16) << 8 >> 8) / 8388608


def db(x):
    return 10 * np.log10(np.mean(x ** 2) + 1e-12)


def loudest(x, n=4800):
    return max(db(x[i:i + n]) for i in range(0, max(1, len(x) - n), n // 2))


def spectrum(x):
    n = 1 << int(np.ceil(np.log2(len(x))))
    return np.abs(np.fft.rfft(x * np.hanning(len(x)), n)) ** 2, np.fft.rfftfreq(n, 1 / RATE)


def bands(x):
    p, f = spectrum(x)
    whole = p.sum() + 1e-20
    return [round(float(10 * np.log10(p[(f >= a) & (f < b)].sum() / whole + 1e-9))) for a, b in zip(BANDS, BANDS[1:])]


def centre(x):
    p, f = spectrum(x)
    keep = (f > 30) & (f < 16000)
    return round(float(2 ** ((p[keep] * np.log2(f[keep])).sum() / (p[keep].sum() + 1e-20))))


def picture(x):
    edges = 40 * 2 ** (np.arange(25) / 2.8)
    frames = [x[int(s):int(s) + 2048] for s in np.geomspace(1, max(2, len(x) - 2100), 24)]
    rows = []
    for part in frames:
        p, f = spectrum(part)
        rows.append([10 * np.log10(p[(f >= a) & (f < b)].sum() + 1e-10) for a, b in zip(edges, edges[1:])])
    rows = np.array(rows)
    return np.maximum(rows - rows.max(), -50)


def apart(a, b):
    return round(float(np.sqrt(((picture(a) - picture(b)) ** 2).mean())), 1)


def pitch(x, near):
    p, f = spectrum(x)
    found = []
    for h in (1, 2):
        keep = np.nonzero(np.abs(12 * np.log2(np.maximum(f, 1) / (near * h))) < 1.5)[0]
        found.append(round(float(1200 * np.log2(f[keep[np.argmax(p[keep])]] / (near * h)))))
    return found


def course(x, near):
    size = max(4096, int(12 * RATE / near))
    found = []
    for at in (0.02, 0.06, 0.1, 0.15, 0.2, 0.3, 0.5):
        part = x[int(at * RATE):int(at * RATE) + size]
        if len(part) < size or np.abs(part).max() < 1e-4:
            break
        p = np.abs(np.fft.rfft(part * np.hanning(size), 1 << 17)) ** 2
        f = np.fft.rfftfreq(1 << 17, 1 / RATE)
        span = np.nonzero((f > near * 0.35) & (f < near * 1.5))[0]
        found.append(round(float(1200 * np.log2(f[span[np.argmax(p[span])]] / near))))
    return found


def keep(path, x):
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(np.clip(np.round(x * 32767), -32768, 32767).astype('<i2').tobytes())


folder, facts = pathlib.Path(sys.argv[1]), json.loads(pathlib.Path(sys.argv[2]).read_text())
pictures = {}
for name, fact in facts.items():
    for path in sorted(folder.glob(name + '_?-test.wav')):
        x, step = read(path), round(fact['gap'] * RATE)
        parts = [x[i * step:(i + 1) * step] for i in range(12)]
        soft, firm, equal, low, high = parts[0], parts[1], parts[2:10], parts[10], parts[11]
        level = loudest(equal[0])
        whole = 10 ** ((-20 - level) / 20)
        for number, (what, part) in enumerate({'soft': soft, 'firm': firm, 'eight-equal': x[2 * step:10 * step], 'lowest': low, 'highest': high}.items(), 1):
            keep(folder / f'{path.stem[:-5]}-{number}-{what}.wav', part * whole)
        hz = 440 * 2 ** ((fact['note'] - 69) / 12)
        heard = [p[:round((fact['hold'] + 0.15) * RATE)] for p in parts]
        ends = np.nonzero(np.abs(equal[0]) > np.abs(equal[0]).max() * 0.01)[0][-1] / RATE
        wild = read(folder / path.name.replace('-test', '-wild'))
        blocks = [loudest(wild[i:i + RATE]) for i in range(0, 8 * RATE - RATE + 1, RATE)]
        pictures[path.stem[:-5]] = picture(equal[0] / (np.abs(equal[0]).max() + 1e-9))
        print(path.stem[:-5], json.dumps({
            'level': round(level, 1), 'peak': round(float(np.abs(x).max()), 2), 'offset': round(float(x.mean()), 4), 'soft to firm dB': round(loudest(firm) - loudest(soft), 1),
            'tone soft/equal/firm': [centre(heard[0]), centre(heard[2]), centre(heard[1])], 'soft against firm': apart(soft / np.abs(soft).max(), firm / np.abs(firm).max()),
            'equal notes apart': [apart(equal[0], e) for e in equal[1:]], 'low/high dB': [round(loudest(low) - level, 1), round(loudest(high) - level, 1)],
            'bands': bands(heard[2]), 'cents': pitch(heard[2][len(heard[2]) // 3:], hz), 'course cents': course(equal[0], hz), 'ends s': round(float(ends), 2), 'wild dB': [round(b - level) for b in blocks], 'wild peak': round(float(np.abs(wild).max()), 2)}))
names = list(pictures)
for i, a in enumerate(names):
    near = sorted((round(float(np.sqrt(((pictures[a] - pictures[b]) ** 2).mean())), 1), b) for b in names if b[:-2] != a[:-2])[:3]
    print('nearest', a, near)
