#!/usr/bin/env python3
import json
import os
import socket
import sys

import flight
from jam_clock import clock_for

out, port = sys.argv[1], int(sys.argv[2])
recorded, replayed = os.environ['KO_FLIGHT'], os.environ['ALOOP_SHARED_POOL']
dropped = int(os.environ.get('KO_REPLAY_DROPS', '-1'))
TAIL_SECONDS = 3.0

rate, whole, presses = flight.read(recorded + '-flight-presses')
_, blocks_whole, blocks = flight.read(recorded + '-flight-blocks')
if not whole or not blocks_whole:
    sys.exit('this record has lost its beginning: a replay starts with an empty instrument and cannot reach the state it began in')
marks = flight.moments(blocks)
if not marks:
    sys.exit('this record holds no second of sound')
last_frame = blocks[-1].frame

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
clock = clock_for(out, sock)
ready = []
clock.every(0.1, b'status', ('127.0.0.1', port), ready.append) if clock.virtual else sys.exit('a replay needs the virtual clock')
while not ready:
    clock.sleep(0.1)
clock.stop_polling()

now_there = []
while not now_there:
    clock.sleep(0.1)
    now_there = flight.moments(flight.read(replayed + '-flight-blocks')[2])
frame_here, micros_here = now_there[0]
played_frame, played_micros = marks[0]
clock_shift_ns = int(round((micros_here - (played_micros + (frame_here - played_frame) * 1e6 / rate)) * 1000))

played = 0
for number, (micros, source, message, frame) in enumerate(flight.touches(presses)):
    if number == dropped:
        continue
    clock.sleep_until_ns(micros * 1000 + clock_shift_ns)
    kind, channel, first, second = message
    size = 2 if kind & 0xF0 in (0xC0, 0xD0) else 3
    clock.send(bytes([kind & 0xF0 | channel & 0x0F, first, second][:size]))
    played += 1
clock.sleep(max(0.0, micros_here * 1e-6 + (last_frame - frame_here) / rate + TAIL_SECONDS - clock.now()))
with open(out + '/replay.json', 'w') as f:
    json.dump({'touches': played, 'frames': last_frame}, f)
print('replayed %d touches' % played)
clock.close()
