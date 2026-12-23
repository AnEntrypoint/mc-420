import array
import json
import math
import os
import random
import re
import signal
import socket
import statistics
import subprocess
import sys
import threading
import time

ALOOP, OUT, CONFIG = sys.argv[1:4]
RATE = 48000
POOL = '/dev/shm/aloop-crash-return-pool'
PADS = {0: 2, 1: 3, 2: 4}
PAUSED = 2
LOOP_SECONDS = 2.0
PHASE_TOLERANCE_MS = 3.0
FEED_BLOCK = 480
FEED_BUFFERED_SECONDS = 1.0
SPARE_PADS = {n: (n // 4) * 8 + 2 + n % 4 for n in range(8)}
LOOPS_KEPT = 4
RANDOM_KILLS = 24
MOMENTS = ('playing', 'during a take', 'as a take ends', 'during an erase')
failures = []


class Player:
    def __init__(self):
        self.sounding = True
        self.aplay = subprocess.Popen(['aplay', '-q', '-D', 'hw:LoopA,1,0', '-t', 'raw', '-f', 'S16_LE', '-r', str(RATE), '-c', '2'],
                                      stdin=subprocess.PIPE, stderr=open(OUT + '/feeder.log', 'w'))
        self.thread = threading.Thread(target=self.feed, daemon=True)
        self.thread.start()

    def feed(self):
        silence = bytes(4 * FEED_BLOCK)
        at = 0
        while True:
            block = silence
            if self.sounding:
                block = array.array('h', [int(8000 * math.sin(2 * math.pi * 220 * n / RATE)) for n in range(at, at + FEED_BLOCK) for _ in (0, 1)]).tobytes()
            at += FEED_BLOCK
            try:
                self.aplay.stdin.write(block)
            except (BrokenPipeError, ValueError):
                return


def output_peak(path, seconds):
    size = os.path.getsize(path)
    wanted = int(seconds * RATE) * 4
    with open(path, 'rb') as f:
        f.seek(max(0, size - wanted) // 4 * 4)
        heard = array.array('h', f.read(wanted))
    return max((abs(x) for x in heard), default=0) / 32768.0


def expect(ok, text):
    print('%s %s' % ('ok  ' if ok else 'FAIL', text), flush=True)
    if not ok:
        failures.append(text)


def status(sock):
    sock.sendto(b'status', ('127.0.0.1', 4445))
    reply = json.loads(sock.recv(1 << 20))
    return time.clock_gettime(time.CLOCK_MONOTONIC), reply


def wait_for(sock, seconds, wanted):
    deadline = time.monotonic() + seconds
    last = None
    while time.monotonic() < deadline:
        try:
            last = status(sock)[1]
            if wanted(last):
                return last
        except (OSError, ValueError):
            pass
        time.sleep(0.05)
    return last


def launch(run):
    log = open('%s/aloop-%d.log' % (OUT, run), 'w')
    env = dict(os.environ, ALOOP_SHARED_POOL=POOL)
    return subprocess.Popen([ALOOP, '--config', CONFIG], stdout=log, stderr=subprocess.STDOUT, env=env)


def connect_midi():
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        try:
            return socket.create_connection(('127.0.0.1', 9401), timeout=2)
        except OSError:
            time.sleep(0.1)
    raise SystemExit('no injection socket on tcp/9401')


def tap(midi, pad):
    midi.sendall(bytes([0x90, pad, 127]))
    time.sleep(0.03)
    midi.sendall(bytes([0x80, pad, 0]))


def top_of_phrase(sock, length):
    seen = []
    for _ in range(120):
        at, s = status(sock)
        seen.append((s['sample_clock']['master_phase_samples'] - at * RATE) % length)
        time.sleep(0.011)
    around = seen[0]
    spread = [((x - around + length / 2) % length) - length / 2 for x in seen]
    return (around + statistics.quantiles(spread, n=20)[-1]) % length


def distance_ms(a, b, length):
    return (((a - b + length / 2) % length) - length / 2) * 1000.0 / RATE


def picture(s):
    held = [n for n in range(20) if s['loopers']['wraplen'][n] > 1]
    return {'held': held, 'play': s['loopers']['play'], 'wraplen': [s['loopers']['wraplen'][n] for n in held],
            'latencybias': [s['loopers']['latencybias'][n] for n in held], 'master_len': s['master_len_samples'], 'beats': s['recorded_beats']}


def playing_loops_are(s, mask):
    return s['loopers']['play'] == mask and s['loopers']['rec'] == 0


def loops_in(s):
    return {n for n in range(20) if s['loopers']['content'] >> n & 1}


def record_loop(midi, player, looper, sounding, seconds):
    player.sounding = sounding
    time.sleep(FEED_BUFFERED_SECONDS + 0.2)
    tap(midi, SPARE_PADS[looper])
    time.sleep(seconds)
    tap(midi, SPARE_PADS[looper])
    time.sleep(seconds + 0.6)


def kill_at_random_moments(sock, player, process, run):
    rng = random.Random(420)
    midi = connect_midi()
    for round_number in range(RANDOM_KILLS):
        there = loops_in(status(sock)[1])
        for looper in sorted(set(SPARE_PADS) - there):
            if len(loops_in(status(sock)[1])) >= LOOPS_KEPT:
                break
            record_loop(midi, player, looper, looper % 2 == 0, 1.0)
        time.sleep(0.5)
        before = status(sock)[1]
        there = loops_in(before)
        length = before['master_len_samples']
        top_before = top_of_phrase(sock, length)
        free = min(set(SPARE_PADS) - there)
        doomed = rng.choice(sorted(there))
        moment = MOMENTS[round_number % len(MOMENTS)]
        may_go, may_come = set(), set()
        if moment == 'playing':
            time.sleep(rng.uniform(0.0, 1.2))
        elif moment == 'during a take':
            tap(midi, SPARE_PADS[free])
            time.sleep(rng.uniform(0.0, 1.5))
        elif moment == 'as a take ends':
            tap(midi, SPARE_PADS[free])
            time.sleep(1.0)
            tap(midi, SPARE_PADS[free])
            may_come = {free}
            time.sleep(rng.uniform(0.0, 1.5))
        else:
            midi.sendall(bytes([0x90, SPARE_PADS[doomed], 127]))
            may_go = {doomed}
            time.sleep(rng.uniform(0.9, 1.4))
        process.send_signal(signal.SIGKILL)
        process.wait()
        process = launch(run)
        run += 1
        back = wait_for(sock, 45, lambda s: s['pool'].get('loops_returned', 0) > 0)
        time.sleep(1.0)
        now = status(sock)[1]
        kept = loops_in(now)
        expect(there - may_go <= kept <= there | may_come and back['pool'].get('loops_returned') == len(kept),
               'kill %d, %s: loops %s are back, there were %s' % (round_number + 1, moment, sorted(kept), sorted(there)))
        same = [n for n in kept & there if now['loopers']['wraplen'][n] != before['loopers']['wraplen'][n]]
        expect(not same and now['master_len_samples'] == length, 'kill %d: every loop has its length (changed: %s)' % (round_number + 1, same))
        moved = distance_ms(top_of_phrase(sock, length), top_before, length)
        expect(abs(moved) <= PHASE_TOLERANCE_MS, 'kill %d: the phrase top moved %.3f ms' % (round_number + 1, moved))
        midi = connect_midi()
    return process, run


def main():
    if os.path.exists(POOL):
        os.unlink(POOL)
    sink_path = sys.argv[4]
    player = Player()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.5)
    process = launch(0)
    wait_for(sock, 45, lambda s: s['sample_clock']['audio_samples'] > RATE)
    midi = connect_midi()
    for looper in sorted(PADS):
        tap(midi, PADS[looper])
        time.sleep(LOOP_SECONDS)
        tap(midi, PADS[looper])
        time.sleep(1.5)
    tap(midi, PADS[PAUSED])
    player.sounding = False
    wanted_mask = sum(1 << n for n in PADS if n != PAUSED)
    before = wait_for(sock, 10, lambda s: playing_loops_are(s, wanted_mask))
    expect(before is not None and playing_loops_are(before, wanted_mask) and picture(before)['held'] == sorted(PADS),
           'three loops are recorded, two play and one is paused: %s' % (picture(before) if before else None))
    time.sleep(FEED_BUFFERED_SECONDS + LOOP_SECONDS + 1.0)
    loudness = output_peak(sink_path, LOOP_SECONDS)
    expect(loudness > 0.01, 'the loops sound with the input silent: peak %.4f' % loudness)
    for run in (1, 2):
        length = status(sock)[1]['master_len_samples']
        top_before = top_of_phrase(sock, length)
        was = status(sock)[1]
        expect(was['pool']['loop_journals'] > 0, 'run %d published %d journals' % (run - 1, was['pool']['loop_journals']))
        process.send_signal(signal.SIGKILL)
        process.wait()
        died = time.monotonic()
        process = launch(run)
        back = wait_for(sock, 45, lambda s: s['pool'].get('loops_returned', 0) > 0)
        silent_for = time.monotonic() - died
        expect(back is not None and back['pool'].get('loops_returned') == len(PADS),
               'after kill -9 %s loops return, %.2f s after the crash, %s frames skipped' % (
                   back and back['pool'].get('loops_returned'), silent_for, back and back['pool'].get('frames_away')))
        time.sleep(3.0)
        now = status(sock)[1]
        expect(picture(now) == picture(was), 'same loops, lengths, latency biases, master and play states: %s against %s' % (picture(now), picture(was)))
        heard = output_peak(sink_path, LOOP_SECONDS)
        expect(abs(heard - loudness) < 0.1 * loudness, 'the returned loops sound as loud as before: peak %.4f against %.4f' % (heard, loudness))
        moved = distance_ms(top_of_phrase(sock, length), top_before, length)
        expect(abs(moved) <= PHASE_TOLERANCE_MS, 'the phrase top moved %.3f ms across the crash (at most %.1f)' % (moved, PHASE_TOLERANCE_MS))
        midi = connect_midi()
        tap(midi, PADS[PAUSED])
        resumed = wait_for(sock, 5, lambda s: playing_loops_are(s, wanted_mask | 1 << PAUSED))
        expect(resumed is not None and playing_loops_are(resumed, wanted_mask | 1 << PAUSED), 'a press on the paused pad plays its loop instead of recording over it')
        tap(midi, PADS[PAUSED])
        wait_for(sock, 5, lambda s: playing_loops_are(s, wanted_mask))
        time.sleep(1.5)
    process, runs = kill_at_random_moments(sock, player, process, 3)
    process.send_signal(signal.SIGINT)
    try:
        code = process.wait(timeout=20)
    except subprocess.TimeoutExpired:
        process.kill()
        code = 'no exit within 20 s'
    expect(code == 0, 'a clean stop exits with %s' % code)
    if os.path.exists(POOL):
        os.unlink(POOL)
    for run in range(runs):
        with open('%s/aloop-%d.log' % (OUT, run)) as f:
            for line in f:
                if re.search(r'\[journal\]|fatal|Segmentation', line):
                    print('run %d %s' % (run, line.rstrip()))
    print('crash-return: %s' % ('FAIL' if failures else 'PASS'))
    return 1 if failures else 0


sys.exit(main())
