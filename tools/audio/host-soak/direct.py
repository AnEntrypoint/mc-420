#!/usr/bin/env python3
import argparse
import ctypes as C
import json
import signal
import sys
import time

import numpy as np

RATE, PERIOD, BUFFER, PREFILL = 48000, 480, 4800, 1920
SEARCH = 14400
S32_LE, RW_INTERLEAVED, PLAYBACK, CAPTURE = 10, 3, 0, 1

p = argparse.ArgumentParser(description='Drive the far end of the cable aloop is on and time every click through it.')
p.add_argument('--play', default='hw:Loopback,1,0')
p.add_argument('--cap', default='hw:Loopback,1,0')
p.add_argument('--seconds', type=int, default=4200)
p.add_argument('--out', required=True)
a = p.parse_args()

lib = C.CDLL('libasound.so.2')
lib.snd_strerror.restype = C.c_char_p
for name in ('snd_pcm_readi', 'snd_pcm_writei'):
    f = getattr(lib, name)
    f.restype = C.c_long
    f.argtypes = [C.c_void_p, C.c_void_p, C.c_ulong]


def ok(rc, what):
    if rc < 0:
        sys.exit('%s: %s' % (what, lib.snd_strerror(int(rc)).decode()))
    return rc


def open_pcm(name, stream):
    h, hw, sw = C.c_void_p(), C.c_void_p(), C.c_void_p()
    ok(lib.snd_pcm_open(C.byref(h), name.encode(), stream, 0), 'open ' + name)
    lib.snd_pcm_hw_params_malloc(C.byref(hw))
    lib.snd_pcm_hw_params_any(h, hw)
    ok(lib.snd_pcm_hw_params_set_access(h, hw, RW_INTERLEAVED), 'access')
    ok(lib.snd_pcm_hw_params_set_format(h, hw, S32_LE), 'format')
    ok(lib.snd_pcm_hw_params_set_channels(h, hw, 2), 'channels')
    ok(lib.snd_pcm_hw_params_set_rate(h, hw, RATE, 0), 'rate')
    period, buf = C.c_ulong(PERIOD), C.c_ulong(BUFFER)
    ok(lib.snd_pcm_hw_params_set_period_size_near(h, hw, C.byref(period), None), 'period')
    ok(lib.snd_pcm_hw_params_set_buffer_size_near(h, hw, C.byref(buf)), 'buffer')
    ok(lib.snd_pcm_hw_params(h, hw), 'hw_params ' + name)
    lib.snd_pcm_sw_params_malloc(C.byref(sw))
    lib.snd_pcm_sw_params_current(h, sw)
    ok(lib.snd_pcm_sw_params_set_start_threshold(h, sw, C.c_ulong(BUFFER * 4)), 'start threshold')
    ok(lib.snd_pcm_sw_params(h, sw), 'sw_params')
    return h


n = 96
ref = np.sin(2 * np.pi * 4000 * np.arange(n) / RATE) * np.hanning(n)
energy = float(np.dot(ref, ref))


def signal_block(start, count):
    k = np.arange(start, start + count)
    second = k // RATE
    f = 110.0 * 2 ** ((second % 12) / 12.0)
    t = k / RATE
    tone = (0.18 * np.sin(2 * np.pi * f * t) + 0.08 * np.sin(2 * np.pi * 2.01 * f * t)) * (0.6 + 0.4 * np.sin(4 * np.pi * t))
    phase = k % RATE
    click = np.where(phase < n, 0.6 * ref[np.minimum(phase, n - 1)], 0.0)
    return (np.stack([tone, click], axis=1) * 2147483000.0).astype('<i4')


def put(play, x):
    done = 0
    while done < len(x):
        w = lib.snd_pcm_writei(play, x[done:].ctypes.data, len(x) - done)
        if w < 0:
            return False
        done += w
    return True


stop = []
for s in (signal.SIGINT, signal.SIGTERM):
    signal.signal(s, lambda *_: stop.append(1))
play, cap = open_pcm(a.play, PLAYBACK), open_pcm(a.cap, CAPTURE)
linked = lib.snd_pcm_link(play, cap) == 0
out = open(a.out, 'w', buffering=1)
out.write(json.dumps({'meta': True, 'linked': linked, 'play': a.play, 'cap': a.cap, 'wall': time.time()}) + '\n')
began = time.time()
resyncs = 0
while not stop and time.time() - began < a.seconds:
    for h in (play, cap):
        lib.snd_pcm_drop(h)
        ok(lib.snd_pcm_prepare(h), 'prepare')
    put(play, signal_block(0, PREFILL).copy())
    ok(lib.snd_pcm_start(play), 'start playback')
    if not linked:
        ok(lib.snd_pcm_start(cap), 'start capture')
    written, captured, nxt = PREFILL, 0, 1
    tail, base = np.zeros((0, 2)), 0
    buf = np.zeros((PERIOD, 2), dtype='<i4')
    while not stop and time.time() - began < a.seconds:
        r = lib.snd_pcm_readi(cap, buf.ctypes.data, PERIOD)
        if r < 0 or not put(play, signal_block(written, r).copy()):
            resyncs += 1
            out.write(json.dumps({'resync': resyncs, 'wall': time.time()}) + '\n')
            break
        written += r
        captured += r
        tail = np.concatenate([tail, buf[:r] / 2147483648.0])
        while captured >= nxt * RATE + SEARCH + n:
            i = nxt * RATE - base
            best = None
            for ch in (0, 1):
                c = np.abs(np.correlate(tail[i:i + SEARCH + n, ch], ref, 'valid')) / energy
                j = int(np.argmax(c))
                if best is None or c[j] > best[1]:
                    best = (j, float(c[j]), ch)
            out.write(json.dumps({'wall': time.time(), 'frames': best[0], 'amp': round(best[1], 4), 'ch': best[2]}) + '\n')
            nxt += 1
            keep = min(nxt * RATE - base, len(tail))
            tail, base = tail[keep:], base + keep
out.write(json.dumps({'end': True, 'resyncs': resyncs, 'wall': time.time()}) + '\n')
