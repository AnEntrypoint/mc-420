#!/usr/bin/env python3
import json
import os
import random
import socket
import sys
import threading
import time

from jam_clock import clock_for

out, port, seconds, seed = sys.argv[1], int(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4])
rng = random.Random(seed)
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.settimeout(0.5)
clock = clock_for(out, sock)
log = open(out + '/jam.jsonl', 'w')
lock = threading.Lock()
latest = {}
stopping = threading.Event()
PADS = [r * 8 + 2 + c for r in range(5) for c in range(4)]
KNOBS = [48, 49, 50, 51, 53, 54, 55, 57]


def note(row):
    with lock:
        log.write(json.dumps(row) + '\n')


def take_status(data):
    s = json.loads(data)
    t = clock.now_ns()
    latest.update(s)
    lp, ck = s['loopers'], s['sample_clock']
    rss = 0
    with open('/proc/%d/statm' % pid) as f:
        rss = int(f.read().split()[1]) * 4
    note({'t': t, 'n': ck['audio_samples'], 'mp': ck['master_phase_samples'], 'arm': ck['last_take_arm_sample'], 'ml': s['master_len_samples'],
          'rb': s['recorded_beats'], 'wl': lp['wraplen'], 'rp': lp['readpos'], 'wi': lp['writeidx'], 'sf': lp['stateflags'], 'lb': lp['latencybias'],
          'rec': lp['rec'], 'play': lp['play'], 'sp': s['eff_speed'], 'sh': s['groove']['shuffle'], 'gate': s['playback_gate_samples'],
          'rt': s['alsa_roundtrip_samples'], 'servo': s['servo_roundtrip_samples'], 'bias': s['latency_bias_samples'], 'xr': s['xruns'],
          'skip': s.get('skipped_frames', 0), 'free': s['pool']['free'], 'midi_us': s['midi']['max_input_us'], 'led_us': s['midi']['max_led_us'],
          'led_def': s['midi']['led_deferred'], 'ev': s['midi']['events'], 'clk': s.get('midi_clock'), 'busy': s['core_busy'], 'bpm': s['link']['bpm'],
          'drops': s['pool']['exhausted'], 'rss': rss, 'pl': s.get('play'), 'shape': s.get('instrument_shape'), 'cap': s.get('instrument_capture'),
          'pb': s.get('instrument_playback'), 'states': s.get('sampler_states')})


def take_status_if_whole(data):
    try:
        take_status(data)
    except ValueError:
        pass


def poll():
    while not stopping.is_set():
        begun = time.monotonic_ns()
        try:
            sock.sendto(b'status', ('127.0.0.1', port))
            take_status(sock.recv(65535))
        except (OSError, ValueError):
            continue
        time.sleep(max(0.0, 0.1 - (time.monotonic_ns() - begun) * 1e-9))


def send(*b):
    clock.send(bytes(b))


def did(what, **more):
    note({'t': clock.now_ns(), 'did': what, **more})


def tap(n, hold=0.03, ch=0):
    send(0x90 | ch, n, 127)
    clock.sleep(hold)
    send(0x80 | ch, n, 0)


def until(t):
    clock.sleep(max(0.0, t - clock.now()))


def content():
    return [i for i in range(20) if latest['loopers']['wraplen'][i] > 1 and latest['loopers']['stateflags'][i] < 8 and i in owned]


owned = set()
beat_s = 0.5
bounce_s = float(os.environ.get('KO_BOUNCE_MS', '0')) / 1000.0


def record(slot, beats):
    did('record', slot=slot, beats=beats)
    start = clock.now()
    tap(PADS[slot])
    until(start + beats * beat_s + rng.uniform(-0.04, 0.04))
    tap(PADS[slot])
    owned.add(slot)


def first_loop():
    global beat_s
    beats = rng.choice([1, 2, 4, 4, 8])
    beat_s = 60.0 / rng.uniform(92, 138)
    did('first', beats=beats, bpm=60.0 / beat_s)
    slot = rng.randrange(20)
    if bounce_s > 0.0:
        did('bounce', slot=slot)
        tap(PADS[slot], bounce_s / 2)
        clock.sleep(bounce_s / 2)
        tap(PADS[slot], bounce_s / 2)
        clock.sleep(0.5)
        note({'t': clock.now_ns(), 'bounced': latest['link']['bpm'], 'ml': latest['master_len_samples']})
    record(slot, beats)
    clock.sleep(0.5)


def clear():
    did('clear')
    tap(0x5B, 0.1)
    owned.clear()
    clock.sleep(0.6)
    first_loop()
    if playing_pattern:
        tap(PLAY_MODE)
        did('pattern_resumed')


def overdub():
    free = [i for i in range(20) if i not in owned]
    if len(free) < 4:
        return erase()
    record(rng.choice(free), rng.choice([1, 2, 4, 4, 8, 8, 16]))


def mute():
    if content():
        slot = rng.choice(content())
        did('mute', slot=slot)
        tap(PADS[slot])


ERASE_HOLD_S = float(os.environ.get('KO_ERASE_HOLD_S', '2.4'))


def erase():
    if len(content()) > 1:
        slot = rng.choice(content())
        did('erase', slot=slot)
        owned.discard(slot)
        tap(PADS[slot], ERASE_HOLD_S)


def knobs():
    k = rng.choice(KNOBS)
    did('knob', cc=k)
    for v in list(range(0, 127, 3)) + list(range(126, -1, -3)):
        send(0xB0, k, v)
        clock.sleep(0.004)
    if k in (50, 51):
        send(0xB0, k, 127)


def keys():
    did('keys')
    for _ in range(rng.randrange(3, 16)):
        n = rng.randrange(48, 73)
        send(0x91, n, rng.randrange(40, 127))
        clock.sleep(rng.uniform(0.03, 0.2))
        send(0x81, n, 0)


def shuffle():
    pad = rng.choice([15, 23, 31, 39])
    did('shuffle', pad=pad)
    tap(pad)


def shuffle_brushed():
    shuffle()
    clock.sleep(rng.uniform(0.5, 6.0))
    if latest['groove']['shuffle']:
        tap([15, 23, 31, 39][latest['groove']['shuffle'] - 1])


def punch():
    n = rng.choice([70, 71])
    did('punch', pad=n)
    tap(n, rng.uniform(0.2, 1.5))


def punch_around_stop():
    free = [i for i in range(20) if i not in owned]
    if len(free) < 4 or latest['master_len_samples'] <= 0:
        return erase()
    slot, pad, held_at_stop = rng.choice(free), rng.choice([70, 71]), rng.random() < 0.5
    beat = latest['master_len_samples'] / max(1, latest['recorded_beats']) / 48000.0
    beats = next(b for b in (2, 4, 8, 16) if b * beat * 0.2 > 0.35)
    tap(PADS[slot])
    clock.sleep(beats * beat * 0.8 - 0.15)
    if held_at_stop:
        send(0x90, pad, 127)
    clock.sleep(0.12)
    tap(PADS[slot])
    owned.add(slot)
    clock.sleep(0.08)
    if held_at_stop:
        send(0x80, pad, 0)
    else:
        send(0x90, pad, 127)
    clock.sleep(beats * beat * 0.2 + 0.2)
    send(0x80, pad, 0)
    clock.sleep(0.2)
    did('punch_around_stop', slot=slot, held_at_stop=held_at_stop, wanted=(0.5 if pad == 70 else 2.0) if held_at_stop else 1.0)
    clock.sleep(1.5)


def bank():
    n = rng.choice([67, 68])
    did('bank', pad=n)
    tap(n)


def repeat():
    n = rng.randrange(82, 87)
    did('repeat', pad=n)
    tap(n, rng.uniform(0.2, 1.0))


def resample():
    free = [i for i in range(20) if i not in owned]
    if len(free) < 4:
        return
    did('resample')
    send(0x90, 0x62, 127)
    clock.sleep(0.1)
    record(rng.choice(free), rng.choice([2, 4]))
    send(0x80, 0x62, 0)


def save_performance():
    did('save')
    tap(REC_BUTTON)
    clock.sleep(1.0)


def sampler_note():
    did('sampler_note')
    playing = [i for i in content() if latest['loopers']['play'] >> i & 1]
    for i in playing:
        tap(PADS[i], 0.02)
    send(0xF9)
    clock.sleep(1.2)
    send(0xF5, 0x91, 60, 110)
    clock.sleep(0.3)
    send(0x81, 60, 0)
    send(0xFD)
    clock.sleep(0.2)
    for i in playing:
        tap(PADS[i], 0.02)


PLAY_MODE = 30
REC_BUTTON = 0x5D
playing_pattern = False
PLAYBACK_ONLY = os.environ.get('KO_SHAPE') == 'playback'
DRUM_HOLD = 66
FIRST_SHELF_KIT_PAD = 4 * 8 + 2


def load_kit():
    clock.sleep(5.0)
    send(0x90, DRUM_HOLD, 127)
    clock.sleep(0.2)
    tap(FIRST_SHELF_KIT_PAD)
    clock.sleep(0.2)
    send(0x80, DRUM_HOLD, 0)
    clock.sleep(0.5)
    did('kit_loaded')


def take_sample_from_input():
    did('sampler_take')
    send(0xF9)
    clock.sleep(1.2)
    send(0x90, 65, 127)
    clock.sleep(0.05)
    send(0xF6)
    clock.sleep(0.75)
    send(0x80, 65, 0)
    send(0xFD)


def wait_for(ok, seconds):
    limit = clock.now() + seconds
    while clock.now() < limit and not ok(latest['play']):
        clock.sleep(0.02)


def record_pattern():
    global playing_pattern
    tap(PLAY_MODE)
    tap(PLAY_MODE)
    wait_for(lambda p: p['mode'] == 2, 1)
    wait_for(lambda p: 0.5 < p['beat'] < 1.5, 20)
    did('pattern_take')
    struck = 0
    while latest['play']['beat'] < 14.0:
        send(0x91, 48 + rng.randrange(25), rng.randrange(40, 127))
        struck += 1
        send(0xB0, 48, rng.randrange(0, 60))
        clock.sleep(beat_s * rng.uniform(0.3, 0.7))
        for n in range(48, 73):
            send(0x81, n, 0)
        clock.sleep(beat_s * rng.uniform(0.2, 0.6))
    tap(PLAY_MODE)
    playing_pattern = True
    clock.sleep(0.3)
    did('pattern_ready', struck=struck, notes=latest['play']['notes'], points=latest['play']['points'])


def arp():
    tap(PLAY_MODE)
    wait_for(lambda p: p['mode'] == 1, 1)
    chord = rng.sample(range(48, 73), rng.randrange(1, 5))
    for n in chord:
        send(0x91, n, 100)
    clock.sleep(0.25)
    did('arp_down', keys=len(chord))
    clock.sleep(rng.uniform(6.0, 14.0))
    did('arp_up')
    clock.sleep(0.05)
    for n in chord:
        send(0x81, n, 0)
    tap(PLAY_MODE)
    tap(PLAY_MODE)
    wait_for(lambda p: p['mode'] == 0, 1)
    clock.sleep(0.3)


def long_take():
    send(0xF9)
    send(0x90, SHIFT, 127)
    clock.sleep(0.15)
    tap(SYNTH_BUTTON)
    clock.sleep(0.15)
    send(0x80, SHIFT, 0)
    clock.sleep(1.5)
    did('long_take')
    began = clock.now()
    tap(PADS[0])
    owned.add(0)
    for k in range(LONG_TAKE_NOTES):
        until(began + 0.5 + k)
        pitch = 48 + k * 7 % 25
        send(0x91, pitch, 100)
        clock.sleep(0.3)
        send(0x81, pitch, 0)
    until(began + LONGEST_LOOP_S + 1.0)
    did('closed_itself')
    until(began + 3 * LONGEST_LOOP_S - 2.0)
    did('played_twice')
    record(1, 8)
    clock.sleep(3.0)
    did('later_take')
    tap(0x5B, 0.1)
    owned.clear()
    clock.sleep(2.0)
    did('cleared')
    first_loop()
    clock.sleep(6.0)
    did('next_first_loop')


def note_latency():
    send(0xF9)
    send(0x90, SHIFT, 127)
    clock.sleep(0.15)
    tap(SYNTH_BUTTON)
    clock.sleep(0.15)
    send(0x80, SHIFT, 0)
    clock.sleep(1.5)
    for cc in (57, 53):
        for value in (1, 0):
            send(0xB0, cc, value)
            clock.sleep(0.02)
    clock.sleep(1.0)
    for _ in range(80):
        did('note')
        send(0x91, 97, 60)
        clock.sleep(0.12)
        send(0x81, 97, 0)
        clock.sleep(0.6 + rng.uniform(0.0, 0.02))


def card_pull():
    did('loops_before')
    first_loop()
    clock.sleep(4.0)
    here = out + '/asound'
    with open(here + '/cards') as f:
        cards = f.read()
    lines = cards.splitlines(True)
    at = next(i for i, line in enumerate(lines) if line.startswith(' 5 '))
    os.rename(here + '/card5', out + '/card5.away')
    with open(here + '/cards', 'w') as f:
        f.write(''.join(lines[:at] + lines[at + 2:]))
    open(here + '/card.off', 'w').close()
    did('pulled')
    clock.sleep(3.0)
    os.unlink(here + '/card.off')
    os.rename(out + '/card5.away', here + '/card5')
    with open(here + '/cards', 'w') as f:
        f.write(cards)
    did('back')
    clock.sleep(16.0)
    did('settled')


def controller_pull():
    what = rng.choice(['nothing', 'pad', 'drum', 'shift', 'key', 'pedal', 'clear'])
    if what == 'pad':
        slot = rng.randrange(20)
        send(0x90, PADS[slot], 127)
        owned.add(slot)
    elif what == 'drum':
        send(0x90, DRUM_HOLD, 127)
    elif what == 'shift':
        send(0x90, SHIFT, 127)
    elif what == 'key':
        send(0x91, 48 + rng.randrange(25), 100)
    elif what == 'pedal':
        send(0xB0, 64, 127)
    elif what == 'clear':
        send(0x90, 0x5B, 127)
    clock.sleep(rng.uniform(0.01, 0.6))
    here = out + '/asound'
    with open(here + '/cards') as f:
        cards = f.read()
    lines = cards.splitlines(True)
    at = next(i for i, line in enumerate(lines) if line.startswith(' 1 '))
    open(here + '/apc.off', 'w').close()
    os.rename(here + '/card1', out + '/card1.away')
    with open(here + '/cards', 'w') as f:
        f.write(''.join(lines[:at] + lines[at + 2:]))
    send(0xFE)
    did('controller_out', held=what)
    clock.sleep(rng.uniform(0.3, 4.0))
    os.unlink(here + '/apc.off')
    os.rename(out + '/card1.away', here + '/card1')
    with open(here + '/cards', 'w') as f:
        f.write(cards)
    did('controller_back')
    clock.sleep(11.0)
    if what == 'clear':
        owned.clear()
        first_loop()
        if playing_pattern:
            tap(PLAY_MODE)
            did('pattern_resumed')


SHIFT = 0x62
SYNTH_BUTTON = 69
LONGEST_LOOP_S = 2879756 / 48000.0
LONG_TAKE_NOTES = 59
pid = int(sys.argv[5])
if clock.virtual:
    clock.every(0.1, b'status', ('127.0.0.1', port), take_status_if_whole)
else:
    threading.Thread(target=poll, daemon=True).start()
while 'loopers' not in latest:
    clock.sleep(0.1)
jam_began = clock.now()
clock.sleep(4)
if PLAYBACK_ONLY:
    load_kit()
else:
    take_sample_from_input()
until(float(os.environ.get('KO_FIRST_LOOP_AT', '0')) + jam_began)
if os.environ.get('KO_LONG_TAKE') == '1':
    long_take()
    seconds = 0.0
elif os.environ.get('KO_NOTE_LATENCY') == '1':
    note_latency()
    seconds = 0.0
elif os.environ.get('KO_CARD_PULL') == '1':
    card_pull()
    seconds = 0.0
else:
    first_loop()
end = clock.now() + seconds
moves = [(overdub, 22), (mute, 18), (knobs, 14), (keys, 12), (shuffle_brushed, 5), (punch, 6), (bank, 4), (repeat, 4), (erase, 8), (resample, 3)]
if os.environ.get('KO_PUNCH_AROUND_STOP') == '1':
    moves.append((punch_around_stop, 40))
if os.environ.get('KO_CONTROLLER_PULL') == '1':
    moves.append((controller_pull, 6))
if os.environ.get('KO_PLAY') == '1' and seconds:
    record_pattern()
    moves.append((arp, 14))
next_note = clock.now() + 30
clear_every = [float(v) for v in os.environ.get('KO_CLEAR_EVERY', '240,420').split(',')]
next_clear = clock.now() + rng.uniform(*clear_every)
save_every = float(os.environ.get('KO_SAVE_EVERY', '0'))
next_save = clock.now() + save_every if save_every > 0 else float('inf')
while clock.now() < end:
    if clock.now() > next_clear:
        next_clear = clock.now() + rng.uniform(*clear_every)
        clear()
    elif clock.now() > next_note:
        next_note = clock.now() + 45
        sampler_note()
    elif clock.now() > next_save:
        next_save = clock.now() + save_every
        save_performance()
    else:
        rng.choices([m for m, _ in moves], [w for _, w in moves])[0]()
    clock.sleep(rng.uniform(0.1, 1.5))
stopping.set()
clock.stop_polling()
clock.sleep(0.6)
log.close()
clock.close()
