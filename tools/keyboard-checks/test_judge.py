import random
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
import judge

START = 1712566046186


class Keyboard:
    def __init__(self, drift=1.00004, held_key_sends=True, drops=(), late=0.0, link_lost=False):
        self.at, self.lines, self.drift = 0.0, [], drift
        self.held_key_sends, self.drops, self.late, self.link_lost, self.count = held_key_sends, set(drops), late, link_lost, 0
        self.random = random.Random(7)

    def send(self, *data, after=20.0):
        self.at += after
        self.count += 1
        if self.count in self.drops:
            return
        stamp = int(self.at * self.drift) % 8192
        packet = bytes([0x80 | stamp >> 7, 0x80 | stamp & 127]) + bytes(data)
        arrives = self.at + 3 + self.random.random() * 7.5 + self.late
        self.lines.append("N %d %s\n" % ((START + arrives) * 1e6, packet.hex()))

    def play(self, channel, note, hold=60, after=200):
        self.send(0x90 | channel, note, 90, after=after)
        self.send(0x80 | channel, note, 0, after=hold)

    def chord_and_knobs(self, held, trio):
        if self.held_key_sends:
            self.send(0x90, held, 80, after=800)
        for note in trio:
            self.play(0, note)
        for knob in range(8):
            for value in (65, 66):
                self.send(0xB0, 20 + knob, value, after=120)
        if self.held_key_sends:
            self.send(0x80, held, 0, after=300)

    def session(self):
        self.chord_and_knobs(49, (60, 64, 67))
        self.chord_and_knobs(50, (62, 65, 69))
        self.at += 3000
        value = 30
        for _ in range(24):
            value += 1
            self.send(0xB0, 20, value, after=80)
        self.at += 600
        for _ in range(24):
            value -= 1
            self.send(0xB0, 20, value, after=80)
        for _ in range(3):
            self.at += 700
            for _ in range(5):
                value += 3
                self.send(0xB0, 20, value, after=12)
        self.at += 3000
        self.tapping = self.count
        for _ in range(20):
            self.play(0, 60, hold=40, after=90)
        self.at += 1500
        for _ in range(20):
            self.play(9, 36, hold=40, after=90)
        self.at += 3000
        self.send(0x90, 64, 90)
        self.send(0x80, 64, 0, after=10000)
        if self.link_lost:
            self.lines.append("E %d lost\n" % ((START + self.at + 50) * 1e6))
            self.at += 4000
            self.lines.append("E %d connected\n" % ((START + self.at) * 1e6))
        for _ in range(25):
            self.play(0, 67, hold=50, after=250)
        return self.lines


def judged(lines):
    story = judge.Story()
    for line in lines:
        story.take(line)
    return story, judge.verdicts(story)


def expect(what, results, wanted):
    got = [r[0] for r in results]
    ok = got == wanted
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        for r in results:
            print("      ", r)
    return ok


def main():
    good = True
    good &= expect("all four checks pass", judged(Keyboard().session())[1], [True] * 4)
    good &= expect("a held key that sends nothing fails check 1 only", judged(Keyboard(held_key_sends=False).session())[1], [False, True, True, True])
    plan = Keyboard()
    plan.session()
    good &= expect("a lost press fails check 3 only", judged(Keyboard(drops=[plan.tapping + 9]).session())[1], [True, True, False, True])
    good &= expect("a lost release fails check 3 only", judged(Keyboard(drops=[plan.tapping + 10]).session())[1], [True, True, False, True])
    good &= expect("a lost link fails check 4 only", judged(Keyboard(link_lost=True).session())[1], [True, True, True, False])
    good &= expect("nothing played proves nothing", judged([])[1], [None] * 4)
    good &= expect("half a check 1 is no pass", judged(Keyboard().session()[:10])[1], [False, None, None, None])
    whole = list(judge.messages_in(bytes([0x80, 0xFE, 0x90, 60, 64, 0xFF, 62, 64, 0x81, 0x80, 60, 0])))
    fits = [(s, d.hex()) for s, d in whole] == [(126, "903c40"), (127, "903e40"), (129, "803c00")]
    print("%s several messages in one packet, running status, the stamp passing 127" % ("ok  " if fits else "FAIL"))
    clocks = [d.hex() for _, d in judge.messages_in(bytes.fromhex("bccff8"))] == ["f8"]
    print("%s a clock pulse" % ("ok  " if clocks else "FAIL"))
    return 0 if good and fits and clocks else 1


if __name__ == "__main__":
    sys.exit(main())
