import argparse
import json
import re
import socket
import sys
import time

TELEMETRY = ('127.0.0.1', 4445)
SHAPE_NUMBERS = {0: 'duplex', 1: 'split', 2: 'playback', 3: 'capture'}
EXPECTED_SHAPE = {'duplex': 'duplex', 'split': 'split', 'split-named': 'split', 'playback': 'playback', 'capture': 'capture'}
WARM_UP_SECONDS = 3.0
POLL_SECONDS = 0.25
RATE_TOLERANCE = 0.01


def query(sock):
    sock.sendto(b'status', TELEMETRY)
    return json.loads(sock.recv(1 << 20))


def poll(sock, deadline):
    while time.monotonic() < deadline:
        try:
            status = query(sock)
            return time.monotonic(), status
        except (OSError, ValueError):
            time.sleep(0.1)
    return None, None


def shape_named(status):
    shape = status.get('instrument_shape')
    return SHAPE_NUMBERS.get(shape, str(shape)) if isinstance(shape, int) else shape


def card_index(card_id):
    for n in range(32):
        try:
            with open('/proc/asound/card%d/id' % n) as f:
                if f.read().strip() == card_id:
                    return n
        except OSError:
            continue
    return -1


def hw_params(card_id, direction):
    index = card_index(card_id)
    if index < 0:
        return {'state': 'no card'}
    try:
        with open('/proc/asound/card%d/pcm0%s/sub0/hw_params' % (index, direction)) as f:
            text = f.read()
    except OSError as e:
        return {'state': 'unreadable: %s' % e}
    if text.strip() == 'closed':
        return {'state': 'closed'}
    fields = dict(re.findall(r'^(\w+): (\S+)', text, re.M))
    return {'state': 'open', 'format': fields.get('format'), 'rate': int(fields['rate']) if 'rate' in fields else None,
            'period_size': fields.get('period_size'), 'buffer_size': fields.get('buffer_size')}


def slope(points):
    n = len(points)
    mt = sum(t for t, _ in points) / n
    ms = sum(s for _, s in points) / n
    num = sum((t - mt) * (s - ms) for t, s in points)
    den = sum((t - mt) ** 2 for t, _ in points)
    return num / den if den > 0 else 0.0


def check(args):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.5)
    report = {'shape': args.shape, 'rate': args.rate, 'format': args.format, 'kernel_hz': args.kernel_hz,
              'periods': args.periods, 'failures': []}
    fail = report['failures'].append
    deadline = time.monotonic() + 45
    answered = opened = False
    while not opened and time.monotonic() < deadline:
        at, status = poll(sock, deadline)
        answered = answered or status is not None
        opened = status is not None and bool(status.get('instrument_capture') or status.get('instrument_playback'))
        if not opened:
            time.sleep(POLL_SECONDS)
    if not answered:
        fail('no telemetry answer on udp/4445 within 45 s')
        return report
    if not opened:
        fail('telemetry answered but no instrument opened within 45 s')
        return report
    time.sleep(WARM_UP_SECONDS)
    points = []
    first = last = None
    window_end = time.monotonic() + args.seconds
    while time.monotonic() < window_end:
        at, status = poll(sock, time.monotonic() + 2)
        if status is None:
            fail('telemetry stopped answering')
            break
        points.append((at, status['sample_clock']['audio_samples']))
        first = first or status
        last = status
        time.sleep(POLL_SECONDS)
    if len(points) < 8 or first is None:
        fail('fewer than 8 telemetry polls in the window')
        return report
    measured = slope(points)
    report['window_seconds'] = round(points[-1][0] - points[0][0], 2)
    report['audio_samples_per_second'] = round(measured, 1)
    report['rate_error_percent'] = round(100.0 * (measured / args.rate - 1.0), 3)
    report['xruns_in_window'] = last['xruns'] - first['xruns']
    report['xruns_at_end'] = last['xruns']
    report['instrument_shape'] = shape_named(last)
    report['instrument_capture'] = last.get('instrument_capture')
    report['instrument_playback'] = last.get('instrument_playback')
    want_capture = 'hw:%s,0' % args.capture_card if args.capture_card else ''
    want_playback = 'hw:%s,0' % args.playback_card if args.playback_card else ''
    if abs(measured / args.rate - 1.0) > RATE_TOLERANCE:
        fail('audio_samples advance at %.1f/s, not %d/s within 1 %%' % (measured, args.rate))
    if report['xruns_in_window'] > args.xrun_bound:
        fail('%d xruns in the window, bound %d' % (report['xruns_in_window'], args.xrun_bound))
    if report['instrument_shape'] != EXPECTED_SHAPE[args.shape]:
        fail('instrument_shape is %r, not %r' % (report['instrument_shape'], EXPECTED_SHAPE[args.shape]))
    if report['instrument_capture'] != want_capture:
        fail('instrument_capture is %r, not %r' % (report['instrument_capture'], want_capture))
    if report['instrument_playback'] != want_playback:
        fail('instrument_playback is %r, not %r' % (report['instrument_playback'], want_playback))
    streams = {}
    for card, direction in (('LoopA', 'p'), ('LoopA', 'c'), ('LoopB', 'p'), ('LoopB', 'c')):
        opened = card == (args.playback_card if direction == 'p' else args.capture_card)
        params = hw_params(card, direction)
        streams['%s pcm0%s' % (card, direction)] = params
        if opened and (params.get('format') != args.format or params.get('rate') != args.rate):
            fail('%s pcm0%s runs %s at %s Hz, not %s at %d Hz' % (card, direction, params.get('format'), params.get('rate'), args.format, args.rate))
        if not opened and params.get('state') != 'closed':
            fail('%s pcm0%s is %s while this shape must leave it closed' % (card, direction, params.get('state')))
    report['streams'] = streams
    return report


def table(path):
    with open(path) as f:
        rows = [json.loads(line) for line in f if line.strip()]
    for r in rows:
        verdict = r.get('verdict') or ('PASS' if not r.get('failures') else 'FAIL: ' + '; '.join(r['failures']))
        print('%-12s %6s %-9s %10s samples/s %8s %% xruns %4s  %s' % (
            r.get('shape'), r.get('rate'), r.get('format'), r.get('audio_samples_per_second', '-'),
            r.get('rate_error_percent', '-'), r.get('xruns_in_window', '-'), verdict))


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--table')
    p.add_argument('--shape', choices=sorted(EXPECTED_SHAPE))
    p.add_argument('--rate', type=int)
    p.add_argument('--format')
    p.add_argument('--seconds', type=float, default=20.0)
    p.add_argument('--capture-card', default='')
    p.add_argument('--playback-card', default='')
    p.add_argument('--kernel-hz', type=int, default=0)
    p.add_argument('--periods', type=int, default=0)
    p.add_argument('--xrun-bound', type=int, default=2)
    p.add_argument('--report')
    args = p.parse_args()
    if args.table:
        table(args.table)
        return 0
    report = check(args)
    report['verdict'] = 'PASS' if not report['failures'] else 'FAIL'
    line = json.dumps(report)
    print(line)
    if args.report:
        with open(args.report, 'w') as f:
            f.write(line + '\n')
    return 0 if not report['failures'] else 1


if __name__ == '__main__':
    sys.exit(main())
