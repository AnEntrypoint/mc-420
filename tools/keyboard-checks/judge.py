import argparse
import sys
import time

PADS = 9
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
ROUNDS = [("FX and C#", 1, [0, 4, 7]), ("SEQ and D", 2, [2, 5, 9])]
STAMP_WRAPS_MS = 8192
CLOCK_WINDOW_MS = 15000
LATE_MS = 50
TAPS = 20


def name(note):
    return "%s%d" % (NAMES[note % 12], note // 12 - 1)


class Message:
    def __init__(self, at_ms, stamp_ms, data):
        self.at, self.stamp, self.data = at_ms, stamp_ms, data
        self.kind, self.channel = data[0] & 0xF0, data[0] & 15
        self.late = 0.0

    @property
    def on(self):
        return self.kind == 0x90 and self.data[2] > 0

    @property
    def off(self):
        return self.kind == 0x80 or (self.kind == 0x90 and self.data[2] == 0)

    @property
    def cc(self):
        return self.kind == 0xB0

    @property
    def key(self):
        return (self.channel, self.data[1])

    def reads(self):
        if self.on:
            return "ch %d %s %s on, velocity %d" % (self.channel + 1, "pad" if self.channel == PADS else "key", "%d %s" % (self.data[1], name(self.data[1])), self.data[2])
        if self.off:
            return "ch %d %d %s off" % (self.channel + 1, self.data[1], name(self.data[1]))
        if self.cc:
            return "ch %d CC %d = %d" % (self.channel + 1, self.data[1], self.data[2])
        if self.kind == 0xE0:
            return "ch %d bend %d" % (self.channel + 1, (self.data[1] | self.data[2] << 7) - 8192)
        return ""


def messages_in(packet):
    if len(packet) < 3 or packet[0] & 0xC0 != 0x80:
        return
    high, low, status, at = (packet[0] & 0x3F) << 7, None, None, 1
    in_sysex = False
    while at < len(packet):
        byte = packet[at]
        if byte & 0x80:
            following = packet[at + 1] if at + 1 < len(packet) else None
            if low is not None and (byte & 0x7F) < low:
                high = (high + 128) % STAMP_WRAPS_MS
            low = byte & 0x7F
            at += 1
            if following is None or not following & 0x80:
                if in_sysex:
                    continue
            else:
                at += 1
                if following >= 0xF8:
                    yield high | low, bytes([following])
                    continue
                if following == 0xF0:
                    in_sysex, status = True, None
                    continue
                if following == 0xF7:
                    in_sysex = False
                    continue
                status = following
        elif in_sysex:
            at += 1
            continue
        if status is None or status >= 0xF0:
            at += 1
            continue
        size = 1 if status & 0xF0 in (0xC0, 0xD0) else 2
        data = packet[at:at + size]
        if len(data) < size or any(b & 0x80 for b in data):
            return
        at += size
        yield high | (low or 0), bytes([status]) + bytes(data)


class Story:
    def __init__(self):
        self.messages, self.links, self.clock = [], [], 0
        self.first, self.stamps, self.wraps = None, [], 0

    def take(self, line):
        words = line.split()
        if len(words) < 3 or words[0] not in ("N", "E"):
            return []
        at = int(words[1]) / 1e6
        if self.first is None:
            self.first = at
        at -= self.first
        if words[0] == "E":
            self.links.append((at, words[2]))
            self.stamps = []
            return []
        try:
            packet = bytes.fromhex(words[2])
        except ValueError:
            return []
        new = []
        for stamp, data in messages_in(packet):
            if self.stamps:
                expected = self.stamps[-1][1] + at - self.stamps[-1][0]
                self.wraps = round((expected - stamp) / STAMP_WRAPS_MS) * STAMP_WRAPS_MS
            unwrapped = stamp + self.wraps
            self.stamps.append((at, unwrapped))
            while at - self.stamps[0][0] > CLOCK_WINDOW_MS:
                self.stamps.pop(0)
            if len(data) == 1:
                self.clock += 1
                continue
            m = Message(at, unwrapped, data)
            m.late = at - unwrapped - min(a - s for a, s in self.stamps)
            self.messages.append(m)
            new.append(m)
        return new


def release_of(messages, press):
    after = messages.index(press) + 1
    return next((m for m in messages[after:] if m.key == press.key and (m.off or m.on)), None)


def first_check(messages):
    parts, whole, end, start_at = [], True, None, 0
    for title, held_class, trio in ROUNDS:
        ons = [m for m in messages[start_at:] if m.on and m.channel != PADS]
        found = next((ons[i:i + 3] for i in range(len(ons) - 2) if [m.data[1] % 12 for m in ons[i:i + 3]] == trio
                      and ons[i].data[1] < ons[i + 1].data[1] < ons[i + 2].data[1] and ons[i + 2].at - ons[i].at < 15000), None)
        if not found:
            heard = sorted({name(m.data[1]) for m in ons})
            parts.append("%s: the three keys %s did not arrive%s" % (title, " ".join(NAMES[n] for n in trio), " (keys heard: %s)" % ", ".join(heard[:12]) if heard else ""))
            whole = False
            continue
        held = [m for m in ons if m.at < found[0].at and m.data[1] % 12 == held_class and m.data[1] < found[0].data[1] and found[0].at - m.at < 30000]
        numbers, seen, last = [], messages.index(found[-1]) + 1, found[-1].at
        for m in messages[seen:]:
            starts_over = m.cc and m.key in numbers and m.key != numbers[-1]
            if m.on or starts_over or m.at - last > 20000 or (held and m.off and m.key == held[-1].key):
                break
            last, end = m.at, m
            if m.cc and m.key not in numbers:
                numbers.append(m.key)
        notes = 3 + bool(held)
        good = notes == 4 and len(numbers) == 8
        whole = whole and good
        parts.append("%s: %d of 4 notes%s, %d of 8 knobs (CC %s)" % (title, notes, "" if held else " (the held key itself sent none)", len(numbers), " ".join(str(n) for _, n in numbers) or "none"))
        start_at = messages.index(end or found[-1])
    any_round = any("of 8 knobs" in p for p in parts)
    return (whole if any_round else None), "; ".join(parts), (end if any_round else None)


def runs_of_one_knob(messages):
    run = []
    for m in messages:
        if not (m.cc or m.on):
            continue
        if run and (not m.cc or m.key != run[-1].key or m.at - run[-1].at > 8000):
            yield run
            run = []
        if m.cc:
            run.append(m)
    if run:
        yield run


def strokes_of(run):
    strokes = []
    for before, now in zip(run, run[1:]):
        step = now.data[2] - before.data[2]
        way = (step > 0) - (step < 0) or (1 if now.data[2] == 127 else -1 if now.data[2] == 0 else 0)
        flick_ends = len(strokes) >= 2 and now.at - before.at > 180
        if not strokes or flick_ends or (way and way != strokes[-1]["way"]):
            strokes.append({"way": way, "steps": [], "at": before.at, "end": now.at})
        strokes[-1]["steps"].append(step)
        strokes[-1]["end"] = now.at
    return [s for s in strokes if abs(sum(s["steps"])) >= 3 or len(s["steps"]) >= 4]


def second_check(messages):
    run = max(runs_of_one_knob(messages), key=len, default=[])
    if len(run) < 20:
        return None, "one knob turned alone has not been seen yet", None
    strokes = strokes_of(run)
    right = strokes[0] if strokes else None
    back = next((s for s in strokes[1:] if right and s["way"] == -right["way"]), None)
    if not right or not back:
        return None, "CC %d: the turn right and the turn back are not both there yet" % run[0].data[1], None
    flicks = [s for s in strokes[strokes.index(back) + 1:] if s["way"] == right["way"]]
    ends = [m.data[2] in (0, 127) for m in run]
    there, home = abs(sum(right["steps"])), abs(sum(back["steps"]))
    slow = max(abs(s) for s in right["steps"] + back["steps"])
    fast = max((abs(s) for f in flicks for s in f["steps"]), default=0)
    unclear = max(slow, fast) > 63
    good = right["way"] > 0 and (abs(there - home) <= 2 or any(ends)) and slow <= 4 and len(flicks) >= 3 and not unclear
    said = "CC %d: right %d steps in %d messages (%.1f s), back %d steps in %d messages, largest slow step %d; %d flicks, steps %s, largest %d in one message" % (
        run[0].data[1], there, len(right["steps"]), (right["end"] - right["at"]) / 1000, home, len(back["steps"]), slow, len(flicks), " ".join(str(abs(sum(f["steps"]))) for f in flicks) or "none", fast)
    if any(ends):
        said += "; it reached the end of its range (0 or 127), so right and back need not agree"
    if unclear:
        said += "; a step over 63 cannot be told from a turn the other way"
    if right["way"] < 0:
        said += "; turning right counts down"
    return good, said, run[-1]


def taps_on(messages, pads):
    best, run = [], []
    for m in (m for m in messages if m.on):
        fits = (m.channel == PADS) == pads
        if run and (not fits or m.key != run[-1].key or m.at - run[-1].at > 2000):
            run = []
        if fits:
            run = run + [m]
            best = max(best, run, key=len)
    return best


def third_check(messages):
    said, good, started = [], True, False
    for title, pads in (("key", False), ("pad", True)):
        run = taps_on(messages, pads)
        if len(run) < 8:
            said.append("%s: 20 taps not seen yet" % title)
            good = False
            continue
        started = True
        releases = [release_of(messages, m) for m in run]
        let_go = sum(1 for r in releases if r is not None and r.off)
        good = good and len(run) == TAPS and let_go == TAPS
        gaps = [b.at - a.at for a, b in zip(run, run[1:])]
        hardness = [m.data[2] for m in run]
        said.append("%s %s: %d presses, %d releases, fastest two %d ms apart, velocity %d to %d, latest %d ms late" % (title, name(run[0].data[1]), len(run), let_go, min(gaps), min(hardness), max(hardness), max(m.late for m in run)))
    return (good if started else None), "; ".join(said), None


def long_hold(messages, now):
    for m in messages:
        if not m.on or m.channel == PADS:
            continue
        end = release_of(messages, m)
        until = end.at if end else now
        if until - m.at >= 8000 and not any(x.cc for x in messages if m.at < x.at < until):
            return m, end
    return None, None


def fourth_check(messages, links, now):
    held, end = long_hold(messages, now)
    if held is None:
        return None, "a key held for 10 s has not been seen yet"
    after = [m for m in messages if m.at > held.at]
    taps = [m for m in after if m.on]
    stuck = sorted({name(m.data[1]) for m in taps + [held] if release_of(messages, m) is None})
    doubled = sum(1 for m in taps + [held] if (r := release_of(messages, m)) is not None and r.on)
    lost = [at for at, what in links if what == "lost" and at > held.at]
    late = sorted(m.late for m in after)
    worst = late[-1] if late else 0.0
    said = "key %s held %.1f s%s; %d taps after it, %d not let go%s, %d presses without the release between; link lost %d times; half within %d ms, latest %d ms late" % (
        name(held.data[1]), ((end.at if end else now) - held.at) / 1000, "" if end and end.off else " (no release yet)", len(taps), len(stuck), " (%s)" % ", ".join(stuck) if stuck else "", doubled, len(lost), late[len(late) // 2] if late else 0, worst)
    if len(taps) < 10 or end is None:
        return None, said
    return not stuck and not doubled and not lost and worst <= LATE_MS, said


def verdicts(story):
    messages = story.messages
    now = messages[-1].at if messages else 0
    first, first_said, first_end = first_check(messages)
    rest = messages[messages.index(first_end) + 1:] if first_end else messages
    held, _ = long_hold(rest, now)
    second, second_said, _ = second_check(rest)
    before_hold = rest[:rest.index(held)] if held else rest
    third, third_said, _ = third_check(before_hold)
    fourth, fourth_said = fourth_check(rest, story.links, now)
    return [(first, first_said), (second, second_said), (third, third_said), (fourth, fourth_said)]


def print_verdicts(story):
    print("\n== verdict after %d messages (and %d clock and transport bytes)" % (len(story.messages), story.clock))
    for number, (good, said) in enumerate(verdicts(story), 1):
        print("check %d: %s  %s" % (number, "not done" if good is None else "PASS" if good else "FAIL", said))
    lost = None
    for at, what in story.links:
        if what == "lost":
            lost = at
        elif lost is not None:
            print("link away for %.1f s" % ((at - lost) / 1000))
            lost = None
    print("", flush=True)


def main():
    options = argparse.ArgumentParser()
    options.add_argument("--log")
    options.add_argument("--quiet", action="store_true")
    chosen = options.parse_args()
    story, shown, said_at, failed = Story(), None, time.monotonic(), False
    keep = open(chosen.log, "w") if chosen.log else None
    try:
        for line in sys.stdin:
            if line[0] in "IF":
                print(line[2:].strip(), flush=True)
                failed = failed or line[0] == "F"
            elif keep:
                keep.write(line)
            for m in story.take(line):
                said_at = time.monotonic()
                if not chosen.quiet:
                    print("%10.1f ms  %-9s %s" % (m.at, m.data.hex(" "), m.reads()), flush=True)
            if line[0] == "A" and time.monotonic() - said_at > 3 and story.messages:
                now = [v[0] for v in verdicts(story)]
                if now != shown:
                    shown = now
                    print_verdicts(story)
    except KeyboardInterrupt:
        pass
    if keep:
        keep.close()
    print_verdicts(story)
    return 1 if failed or any(v[0] is False for v in verdicts(story)) else 0


if __name__ == "__main__":
    sys.exit(main())
