import collections

from lab_link import OURS, micros

EMPTY, RECORDS, FINISHING, PLAYS, MUTED = range(5)
STATE_NAMES = ["empty", "records", "finishing", "plays", "muted"]
LOOPS, VISIBLE_LOOPS, SYNTH_NUMBERS = 20, 16, 50
PARTS_OF_A_BEAT = 64
ELITE, CONTROLS_THERE, WANTS_BEAT = 3, 1, 8
PADS, KEYS, SYNTH, FUNCTIONS = 9, 12, 14, 15
REC, STOP, UNDO, CLEAR_ALL, THROW_AWAY = 95, 81, 94, 91, 111
AUTOMATION_TAP = 124
FIRST_DIAL, FIRST_LOOP_LEVEL = 20, 36


def wide(low, high):
    return low | high << 7


class ReferenceKeyboard:
    def __init__(self, state=CONTROLS_THERE):
        self.session = 0
        self.state = state
        self.frames = 0
        self.lost_frames = 0
        self.sessions = 0
        self.bpm = 0.0
        self.loops = [EMPTY] * LOOPS
        self.volume = [None] * LOOPS
        self.length = [0] * LOOPS
        self.place = [(0, 0)] * LOOPS
        self.values = [None] * 11
        self.synth = [None] * SYNTH_NUMBERS
        self.holds = [0] * LOOPS
        self.outlines = {}
        self.names = {}
        self.pending = None
        self.hold = None
        self.undo = None
        self.automation = None
        self.said_bye = False
        self.foreign = collections.Counter()
        self.heard = collections.Counter()
        self.heard_bytes = 0
        self.first_kind = None
        self.changes = []

    def hello(self):
        return OURS + bytes([0x41, ELITE, self.session & 127, self.session >> 7, self.state, 0xF7])

    def refresh(self):
        return OURS + bytes([0x45, 0, 0, 0, 0, 0xF7])

    def place_now(self, loop, at):
        parts, when = self.place[loop]
        return (parts + (at - when) * self.bpm / 60e6 * PARTS_OF_A_BEAT) % max(1, self.length[loop])

    def hear(self, at, message):
        self.heard_bytes += len(message)
        if message[:5] != OURS or message[-1] != 0xF7:
            self.foreign[message[0]] += 1
            return None
        kind, p = message[5], message[6:-1]
        self.heard[kind] += 1
        if kind == 0x01:
            return self.announced(wide(p[1], p[2]), p[3])
        if kind == 0x0F:
            self.said_bye = True
            return None
        self.frames = (self.frames + 1) & 127
        if self.first_kind is None:
            self.first_kind = kind
        self.keep(at, kind, p)
        return None

    def announced(self, session, frames):
        if session != self.session:
            self.session, self.frames, self.first_kind = session, 0, None
            self.sessions += 1
        lost = frames != self.frames
        self.frames = frames
        if lost:
            self.lost_frames += 1
            return self.refresh()
        return None

    def keep(self, at, kind, p):
        if kind == 0x1C:
            fresh = [p[n // 2] >> 3 * (n % 2) & 7 for n in range(LOOPS)]
            self.changes += [(at, n, state) for n, state in enumerate(fresh) if state != self.loops[n]]
            self.loops = fresh
        elif kind == 0x10:
            self.bpm = wide(p[1], p[2]) / 10
        elif kind == 0x11:
            n = p[0]
            self.volume[n], self.length[n], self.place[n] = p[2], wide(p[3], p[4]), (wide(p[5], p[6]), at)
        elif kind == 0x12:
            self.names[p[0]] = p[1:].decode("ascii")
        elif kind == 0x13:
            self.values[p[0]:p[0] + len(p) - 1] = list(p[1:])
        elif kind == 0x14:
            self.hold = (p[0], p[1], wide(p[2], p[3]), wide(p[4], p[5])) if p[0] else None
        elif kind == 0x15:
            self.undo = (p[0], p[1])
        elif kind == 0x21:
            self.automation = p[0]
        elif kind == 0x19:
            self.synth[p[0]:p[0] + len(p) - 1] = list(p[1:])
        elif kind == 0x1D:
            self.outlines[p[0], p[1] & 3, (p[1] >> 2) + 1] = [part for pair in p[2:] for part in (pair & 7, pair >> 3 & 7)]
        elif kind == 0x1E:
            self.holds = [p[n // 2] >> 3 * (n % 2) & 7 for n in range(LOOPS)]
        elif kind == 0x1F:
            self.pending = (p[0], p[1], wide(p[2], p[3]), at)

    def screen(self):
        return {"loops": self.loops, "volume": [v if s != EMPTY else None for v, s in zip(self.volume, self.loops)],
                "length": [v if s in (PLAYS, MUTED) else None for v, s in zip(self.length, self.loops)], "values": self.values, "synth": self.synth, "names": self.names}


class Radio:
    def __init__(self, link, rng, delay_ms, stall_share, stall_ms):
        self.link, self.rng = link, rng
        self.delay_ms, self.stall_share, self.stall_ms = delay_ms, stall_share, stall_ms
        self.outgoing, self.incoming = collections.deque(), collections.deque()
        self.last_out = self.last_in = 0

    def late_by(self):
        stall = self.rng.uniform(0, self.stall_ms) if self.rng.random() < self.stall_share else 0
        return int(1000 * (self.rng.uniform(0, self.delay_ms) + stall))

    def send(self, midi):
        now = micros()
        self.last_out = max(self.last_out, now + self.late_by())
        self.outgoing.append((self.last_out, self.link.pack(midi, now)))

    def exchange(self, wait_seconds):
        now = micros()
        try:
            while self.outgoing and self.outgoing[0][0] <= now:
                self.link.post(self.outgoing.popleft()[1])
        except ConnectionError:
            self.outgoing.clear()
        due = [q[0][0] for q in (self.outgoing, self.incoming) if q]
        wait = min([wait_seconds] + [max(0, d - now) / 1e6 for d in due])
        try:
            received = self.link.receive(wait)
        except ConnectionError:
            if not self.incoming:
                raise
            received = []
        for at, message in received:
            self.last_in = max(self.last_in, at + self.late_by())
            self.incoming.append((self.last_in, message))
        now = micros()
        while self.incoming and self.incoming[0][0] <= now:
            yield self.incoming.popleft()

    def drop(self):
        self.link.close()
