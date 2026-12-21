import json
import sys
import struct

import numpy as np

d = sys.argv[1]


def wav_frames(path):
    with open(path, 'rb') as f:
        head = f.read(12)
        assert head[:4] == b'RIFF' and head[8:12] == b'WAVE'
        channels = rate = None
        while True:
            hdr = f.read(8)
            if len(hdr) < 8:
                raise ValueError('no data chunk')
            cid, size = hdr[:4], struct.unpack('<I', hdr[4:])[0]
            if cid == b'fmt ':
                fmt = f.read(size)
                channels, rate = struct.unpack('<HI', fmt[2:8])
            elif cid == b'data':
                offset = f.tell()
                break
            else:
                f.seek(size + (size & 1), 1)
    data = np.memmap(path, dtype='<i2', mode='r', offset=offset)
    usable = (len(data) // channels) * channels
    return rate, data[:usable].reshape(-1, channels)


sr, frames = wav_frames(d + '/rec.wav')
total = len(frames)
chunk = sr * 30
n = 96
ref = np.sin(2 * np.pi * 4000 * np.arange(n) / sr) * np.hanning(n)


def onsets(x, start):
    c = np.abs(np.convolve(x, ref[::-1], 'same'))
    th = max(0.25 * c.max(), 1.0) if c.max() > 0 else 1.0
    idx = np.nonzero(c > th)[0]
    keep = []
    for i in idx:
        if not keep or i - keep[-1] > sr // 4:
            keep.append(i)
    return [start + i for i in keep]


ins, outs = [], {2: [], 3: []}
pos = 0
while pos < total:
    base = max(0, pos - sr)
    x = frames[base:min(total, pos + chunk)].astype(np.float64) / 32768.0
    for k, dst in ((1, ins), (2, outs[2]), (3, outs[3])):
        for o in onsets(x[:, k], base):
            if pos <= o < pos + chunk:
                dst.append(o)
    pos += chunk
outch = 2 if len(outs[2]) >= len(outs[3]) else 3
o = np.array(outs[outch])
lat = []
for i in ins:
    j = np.searchsorted(o, i)
    if j < len(o) and o[j] - i < sr // 5:
        lat.append((i / sr, (o[j] - i) / sr * 1000.0))
lat = np.array(lat)
res = {'seconds': round(total / sr, 1), 'input_clicks': len(ins), 'output_channel': outch, 'matched': int(len(lat))}
if len(lat):
    minutes = (lat[:, 0] // 60).astype(int)
    per_min = [(int(m), round(float(np.median(lat[minutes == m, 1])), 2)) for m in np.unique(minutes)]
    pm = np.array(per_min, dtype=float)
    k = np.polyfit(pm[:, 0], pm[:, 1], 1) if len(pm) > 1 else [0.0, pm[0, 1]]
    res.update({
        'latency_ms_first_5min': round(float(np.median(lat[lat[:, 0] < 300, 1])), 2) if (lat[:, 0] < 300).any() else None,
        'latency_ms_last_5min': round(float(np.median(lat[lat[:, 0] > lat[-1, 0] - 300, 1])), 2),
        'latency_ms_min': round(float(lat[:, 1].min()), 2),
        'latency_ms_max': round(float(lat[:, 1].max()), 2),
        'slope_ms_per_hour': round(float(k[0] * 60), 3),
        'per_minute_median_ms': per_min,
    })
rows = [json.loads(l) for l in open(d + '/tele.jsonl') if l.strip()]
if rows:
    t0 = rows[0]['t']
    def rng(k):
        v = [r[k] for r in rows if r.get(k) is not None]
        return {'first': v[0], 'last': v[-1], 'min': min(v), 'max': max(v)} if v else None
    res['telemetry'] = {k: rng(k) for k in ['gate', 'servo', 'alsa', 'bias', 'xruns', 'xc', 'xp']}
    res['telemetry']['stalls_last'] = rows[-1].get('stalls')
    res['telemetry']['per_10min'] = [(int((r['t'] - t0) / 60000), r.get('gate'), r.get('servo'), r.get('alsa'), r.get('xruns')) for r in rows[::600]]
print(json.dumps(res))
