#!/usr/bin/env python3
import argparse
import json
import os
import random
import socket
import statistics
import subprocess
import sys

from lab_link import LabLink, micros
from reference_keyboard import (CLEAR_ALL, EMPTY, FINISHING, FIRST_DIAL, FIRST_LOOP_LEVEL, FUNCTIONS, KEYS, LOOPS, MUTED, PADS, PLAYS, REC, RECORDS, STATE_NAMES,
                                STOP, THROW_AWAY, UNDO, AUTOMATION_TAP, VISIBLE_LOOPS, WANTS_BEAT, CONTROLS_THERE, Radio, ReferenceKeyboard)

RATE = 48000
LIGHT, STATES_KIND = "light", 0x1C


class Joint:
    def __init__(self, a):
        self.a = a
        self.rng = random.Random(a.seed)
        self.faults, self.lights, self.places = [], [], []
        self.keyboard = ReferenceKeyboard(CONTROLS_THERE | WANTS_BEAT)
        self.radio = None
        self.next_hello = 0
        self.weather = (0, 0, 0)
        self.status_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.status_socket.settimeout(1)

    def expect(self, ok, what):
        print(("ok   " if ok else "FAIL ") + what, flush=True)
        if not ok:
            self.faults.append(what)

    def status(self):
        for _ in range(20):
            try:
                self.status_socket.sendto(b"status", (self.a.status_host, self.a.status_port))
                return json.loads(self.status_socket.recv(65535))
            except (OSError, ValueError):
                continue
        raise SystemExit("the MC-420 does not answer")

    def connect(self, patience_seconds=30):
        until = micros() + patience_seconds * 1000000
        while True:
            try:
                with open(self.a.token_file) as f:
                    token = f.read().strip()
                link = LabLink(self.a.port, token, "SMK37 Instrument")
                break
            except (OSError, SystemExit):
                if micros() > until:
                    raise
                self.wait_blind(0.2)
        self.radio = Radio(link, self.rng, *self.weather)
        self.next_hello = 0

    @staticmethod
    def wait_blind(seconds):
        subprocess.run(["sleep", str(seconds)], check=True)

    def drop(self):
        self.radio.drop()
        self.radio = None

    def run(self, seconds, until=None):
        end = micros() + int(seconds * 1e6)
        while micros() < end:
            if until and until():
                return True
            now = micros()
            if now >= self.next_hello:
                self.radio.send(self.keyboard.hello())
                self.next_hello = now + 1000000
            for at, message in self.radio.exchange(min(0.02, max(0.0, (end - now) / 1e6))):
                answer = self.keyboard.hear(at, message)
                if answer:
                    self.radio.send(answer)
        return bool(until and until())

    def note(self, channel, number, held=0.03):
        self.pressed_at, self.changes_before = micros(), len(self.keyboard.changes)
        self.radio.send(bytes([0x90 | channel, number, 100]))
        self.run(held)
        self.radio.send(bytes([0x80 | channel, number, 0]))

    def pad(self, loop, held=0.03):
        self.note(PADS, 36 + loop, held)

    def function(self, number, held=0.03):
        self.note(FUNCTIONS, number, held)

    def turn(self, control, steps):
        self.radio.send(bytes([0xB0 | FUNCTIONS, control, 64 + steps]))

    def becomes(self, loop, states, seconds, what, at_once=False):
        came = self.run(seconds, lambda: self.keyboard.loops[loop] in states)
        self.expect(came, f"{what}: loop {loop + 1} {STATE_NAMES[self.keyboard.loops[loop]]}")
        if came and at_once:
            self.light_came(loop, states)

    def light_came(self, loop, states):
        came = [at for at, n, state in self.keyboard.changes[self.changes_before:] if n == loop and state in states]
        if came:
            self.lights.append((came[0] - self.pressed_at) / 1000)

    def truth(self):
        s = self.status()
        lp = s["loopers"]
        states = [RECORDS if lp["rec"] >> n & 1 else EMPTY if not lp["content"] >> n & 1 else PLAYS if lp["play"] >> n & 1 else MUTED for n in range(LOOPS)]
        return states, lp, s

    def differences(self):
        states, lp, s = self.truth()
        shown = [RECORDS if state == FINISHING else state for state in self.keyboard.loops]
        found = [f"loop {n + 1} is {STATE_NAMES[states[n]]}, shown {STATE_NAMES[shown[n]]}" for n in range(LOOPS) if states[n] != shown[n]]
        for n in range(LOOPS):
            if states[n] not in (PLAYS, MUTED):
                continue
            if self.keyboard.volume[n] is None or not self.keyboard.length[n]:
                found.append(f"loop {n + 1} has no length or volume yet")
            elif abs(self.keyboard.volume[n] / 127 - lp["vol"][n]) > 0.016:
                found.append(f"loop {n + 1} volume {lp['vol'][n]}, shown {self.keyboard.volume[n] / 127:.2f}")
        if any(states) and abs(self.keyboard.bpm - s["link"]["bpm"]) > 0.11:
            found.append(f"tempo {s['link']['bpm']}, shown {self.keyboard.bpm}")
        return found

    def agrees(self, what, patience_seconds=5):
        found = self.differences()
        for _ in range(int(patience_seconds / 0.25)):
            if not found:
                break
            self.run(0.25)
            found = self.differences()
        self.expect(not found, what + (": both sides agree" if not found else ": " + "; ".join(found[:4])))
        self.measure_places()

    def measure_places(self):
        states, lp, s = self.truth()
        at = micros()
        bpm = s["link"]["bpm"]
        for n in range(LOOPS):
            if states[n] != PLAYS or self.keyboard.loops[n] != PLAYS or lp["wraplen"][n] < RATE // 10 or self.keyboard.length[n] == 0:
                continue
            length = self.keyboard.length[n]
            heard = lp["readpos"][n] / lp["wraplen"][n] * length
            apart = (self.keyboard.place_now(n, at) - heard + length / 2) % length - length / 2
            self.places.append(apart / 64 * 60000 / bpm)

    def live_automation(self):
        self.expect(self.run(5, lambda: self.keyboard.automation == 0), "AUTOMATION is off on the keyboard's glass before the tap")
        for shown, what in ((1, "one AUTOMATION tap puts LIVE on the keyboard's glass"), (0, "the next tap takes it off again")):
            self.function(AUTOMATION_TAP)
            self.expect(self.run(5, lambda: self.keyboard.automation == shown), what)

    def take(self, loop, seconds):
        self.pad(loop)
        self.becomes(loop, (RECORDS,), 3, "an empty pad records", at_once=True)
        self.run(seconds)
        self.pad(loop)
        self.becomes(loop, (PLAYS,), 20, "the same pad finishes it")

    def clear(self):
        self.function(CLEAR_ALL, 3.0)
        self.expect(self.run(5, lambda: not any(self.keyboard.loops)), "CLEAR ALL held empties everything")

    def plain_playing(self):
        self.take(0, 2.0)
        self.agrees("after the first loop")
        self.take(1, 1.6)
        self.pad(1)
        self.becomes(1, (MUTED,), 3, "a playing loop's pad mutes it", at_once=True)
        self.pad(1)
        self.becomes(1, (PLAYS,), 20, "and brings it back")
        self.function(REC)
        self.becomes(2, (RECORDS,), 3, "REC takes the next loop", at_once=True)
        self.run(1.0)
        self.function(THROW_AWAY)
        self.becomes(2, (EMPTY,), 3, "a take thrown away is gone", at_once=True)
        self.function(REC)
        self.becomes(2, (RECORDS,), 3, "REC takes the same loop again")
        self.run(1.2)
        self.pad(3)
        self.becomes(2, (FINISHING, PLAYS), 3, "the next pad finishes the running take")
        self.becomes(3, (RECORDS,), 20, "and records")
        self.run(1.0)
        self.pad(3)
        self.becomes(3, (PLAYS,), 20, "finished")
        for _ in range(12):
            self.turn(FIRST_LOOP_LEVEL + 1, -20)
            self.run(0.01)
        self.agrees("after a loop's level was turned")
        self.radio.send(bytes([0x90 | PADS, 36 + 3, 100]))
        self.becomes(3, (EMPTY,), 8, "a held pad erases")
        self.radio.send(bytes([0x80 | PADS, 36 + 3, 0]))
        self.function(UNDO)
        self.becomes(3, (PLAYS, MUTED), 5, "undo brings it back")
        self.agrees("after erase and undo")
        self.function(STOP)
        self.run(1)
        self.expect(PLAYS not in self.keyboard.loops, "PLAY stops everything")
        self.function(STOP)
        self.expect(self.run(20, lambda: self.keyboard.loops.count(PLAYS) >= 3), "PLAY brings it back")
        self.agrees("after stop and play")

    def lights_at_once(self):
        for turn in range(20):
            muted = self.keyboard.loops[0] == MUTED
            self.pad(0)
            if muted:
                self.run(20, lambda: self.keyboard.loops[0] == PLAYS)
            else:
                self.run(3, lambda: self.keyboard.loops[0] == MUTED)
                self.light_came(0, (MUTED,))
            self.run(self.rng.uniform(0.05, 0.3))

    def many_gestures(self, count):
        for _ in range(count):
            what = self.rng.random()
            loop = self.rng.randrange(VISIBLE_LOOPS)
            if what < 0.55:
                self.pad(loop, self.rng.uniform(0.01, 0.12))
            elif what < 0.65:
                self.function(REC)
            elif what < 0.75:
                self.function(UNDO)
            elif what < 0.9:
                for _ in range(self.rng.randrange(1, 9)):
                    self.turn(FIRST_LOOP_LEVEL + loop, self.rng.randrange(-40, 41))
                    self.turn(FIRST_DIAL + loop % 8, self.rng.randrange(-20, 21))
                    self.run(0.008)
            else:
                self.note(KEYS, 48 + loop, 0.05)
            self.run(self.rng.uniform(0.02, 0.4))
        for n in range(VISIBLE_LOOPS):
            if self.keyboard.loops[n] == RECORDS:
                self.pad(n)
        self.run(20, lambda: RECORDS not in self.keyboard.loops and FINISHING not in self.keyboard.loops)
        self.agrees(f"after {count} random gestures")

    def lost_link(self):
        take = 8
        for held in (False, True):
            before = self.truth()[0]
            self.expect(before[take] == EMPTY, f"loop {take + 1} is free")
            if held:
                self.radio.send(bytes([0x90 | PADS, 36 + take, 100]))
            else:
                self.pad(take)
            self.becomes(take, (RECORDS,), 3, "a take begins" + (", its pad still down" if held else ""))
            self.drop()
            self.wait_blind(5)
            after = self.truth()[0]
            self.expect(after == before[:take] + [RECORDS] + before[take + 1:], "five seconds without a link: the take records on, nothing else changed")
            self.connect()
            self.becomes(take, (RECORDS,), 5, "back again, the keyboard sees the take")
            self.pad(take)
            self.becomes(take, (PLAYS,), 30, "and the same pad finishes it")
            spent = self.truth()[1]["wraplen"][take] / RATE
            self.expect(spent > 4, f"the take went on without the link: the loop is {spent:.1f} s long")
            self.agrees("after the lost link")
            take += 1

    def keyboard_restarts(self):
        self.run(1.5)
        shown = json.dumps(self.keyboard.screen())
        states = self.truth()[0]
        old = self.keyboard
        self.drop()
        self.keyboard = ReferenceKeyboard(old.state)
        self.connect()
        begun = micros()
        self.run(5, lambda: json.dumps(self.keyboard.screen()) == shown)
        whole = (micros() - begun) / 1000
        now = json.dumps(self.keyboard.screen())
        self.expect(now == shown, f"a restarted keyboard shows the same after {whole:.0f} ms" if now == shown else f"a restarted keyboard shows {now} instead of {shown}")
        self.expect(self.keyboard.first_kind == STATES_KIND, "the states came first")
        self.expect(self.truth()[0] == states, "and changed nothing on the MC-420")
        self.agrees("after the keyboard's restart")

    def machine_restarts(self):
        ended = subprocess.Popen(["sh", "-c", self.a.restart])
        try:
            self.run(10, lambda: self.keyboard.said_bye)
        except ConnectionError:
            pass
        self.expect(self.keyboard.said_bye, "the MC-420 says goodbye before it restarts")
        self.radio.link.close()
        ended.wait()
        self.keyboard.said_bye = False
        self.connect(60)
        self.expect(self.run(5, lambda: not any(self.keyboard.loops)), "after its restart the keyboard shows the base state")
        self.take(5, 2.0)
        self.agrees("after the MC-420's restart")

    def play(self):
        self.connect()
        self.expect(self.run(5, lambda: self.keyboard.heard[STATES_KIND] > 0), "HELLO opens the link")
        if any(self.truth()[0]):
            raise SystemExit("there are loops on this MC-420: somebody plays, nothing is pressed")
        self.expect(self.keyboard.first_kind == STATES_KIND, "the states come first")
        self.live_automation()
        for name, weather in (("a good link", (0, 0, 0)), ("a poor link", (15, 0.05, 150))):
            print(f"-- {name}: up to {weather[0]} ms late, {weather[1] * 100:.0f} % up to {weather[2]} ms more")
            self.weather = weather
            self.drop()
            self.connect()
            self.lights.clear()
            self.places.clear()
            self.run(1)
            self.plain_playing()
            self.lights_at_once()
            self.many_gestures(self.a.gestures)
            self.report(name)
            self.clear()
            self.take(0, 2.0)
            self.lost_link()
            self.keyboard_restarts()
            self.clear()
        if self.a.restart:
            self.take(0, 2.0)
            self.machine_restarts()
        self.expect(not self.keyboard.foreign, f"no clock, start or stop came to the keyboard: {dict(self.keyboard.foreign)}")
        self.expect(self.keyboard.lost_frames == 0, "no message was missing")
        print("JOINT " + ("FAIL" if self.faults else "PASS"))
        return 1 if self.faults else 0

    def report(self, name):
        if self.lights:
            print(f"     {name}: press to light, median {statistics.median(self.lights):.1f} ms, worst {max(self.lights):.1f} ms, {len(self.lights)} times")
        if self.places:
            middle = statistics.median(self.places)
            spread = max(abs(p - middle) for p in self.places)
            print(f"     {name}: a loop's place against the engine, median {middle:.1f} ms, at most {spread:.1f} ms from it, {len(self.places)} times")
        print(f"     {name}: {sum(self.keyboard.heard.values())} messages, {self.keyboard.heard_bytes} bytes so far")


def main():
    ask = argparse.ArgumentParser(description="A keyboard made from docs/SMK37-LINK.md plays a real MC-420 over a link with delay, stalls and drops; both sides must agree.")
    ask.add_argument("--port", type=int, default=9402)
    ask.add_argument("--status-host", default="127.0.0.1")
    ask.add_argument("--status-port", type=int, default=4445)
    ask.add_argument("--token-file", required=True)
    ask.add_argument("--seed", type=int, default=4242)
    ask.add_argument("--gestures", type=int, default=60)
    ask.add_argument("--restart", help="command that restarts the MC-420 and returns when it runs again")
    sys.exit(Joint(ask.parse_args()).play())


if __name__ == "__main__":
    os.environ.setdefault("PYTHONUNBUFFERED", "1")
    main()
