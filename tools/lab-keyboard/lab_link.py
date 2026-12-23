#!/usr/bin/env python3
import argparse
import collections
import json
import os
import select
import socket
import sys
import time

KINDS = {0x01: "ANNOUNCE", 0x0F: "BYE", 0x10: "TIME", 0x11: "LOOP", 0x12: "NAME", 0x13: "VALUES", 0x14: "HOLD", 0x15: "UNDO", 0x16: "LIMITING", 0x17: "BEAT", 0x18: "PLACES", 0x19: "SYNTH", 0x1A: "SYNTHTEXT", 0x1B: "NOTTHERE", 0x1C: "STATES", 0x1D: "OUTLINE", 0x1E: "HOLDS", 0x1F: "PENDING"}
OURS = bytes([0xF0, 0x7D, 0x4D, 0x34, 1])


def micros():
    return time.monotonic_ns() // 1000


class LabLink:
    def __init__(self, port, token, name, interval_units=6, mtu=247):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock.sendall(f"{token}\nlink {interval_units} {mtu} {name}\n".encode())
        answer = b""
        while not answer.endswith(b"\n"):
            got = self.sock.recv(1)
            if not got:
                raise SystemExit("the MC-420 closed the connection: is the switch on and the token right?")
            answer += got
        _, interval, room = answer.split()
        self.interval, self.room = int(interval), int(room)
        self.sock.setblocking(False)
        self.raw = b""
        self.running = 0
        self.sysex = None
        self.packets = 0
        self.packet_bytes = 0

    def send(self, midi):
        self.post(self.pack(midi, micros()))

    def pack(self, midi, at_micros):
        stamp = (at_micros // 1000) & 0x1FFF
        header, low = 0x80 | stamp >> 7, 0x80 | (stamp & 127)
        packets, current = [], bytearray([header])
        for byte in midi:
            need = 2 if byte & 0x80 else 1
            if len(current) + need > self.room:
                packets.append(bytes(current))
                current = bytearray([header])
            if byte & 0x80:
                current.append(low)
            current.append(byte)
        packets.append(bytes(current))
        return packets

    def post(self, packets):
        for packet in packets:
            self.sock.sendall(len(packet).to_bytes(2, "big") + packet)

    def receive(self, wait_seconds):
        messages = []
        if not select.select([self.sock], [], [], wait_seconds)[0]:
            return messages
        got = self.sock.recv(65536)
        if not got:
            raise ConnectionError("the MC-420 ended the link")
        at = micros()
        self.raw += got
        while len(self.raw) >= 2:
            size = int.from_bytes(self.raw[:2], "big")
            if len(self.raw) < 2 + size:
                break
            packet, self.raw = self.raw[2:2 + size], self.raw[2 + size:]
            self.packets += 1
            self.packet_bytes += size
            messages += [(at, m) for m in self.unpack(packet)]
        return messages

    def close(self):
        self.sock.close()

    def unpack(self, packet):
        i = 1
        while i < len(packet):
            byte = packet[i]
            if self.sysex is not None and not byte & 0x80:
                self.sysex.append(byte)
                i += 1
                continue
            if byte & 0x80:
                i += 1
                if i >= len(packet):
                    return
                byte = packet[i]
                if byte & 0x80:
                    i += 1
                    if byte >= 0xF8:
                        yield bytes([byte])
                        continue
                    if byte == 0xF7 and self.sysex is not None:
                        whole, self.sysex = bytes(self.sysex + b"\xF7"), None
                        yield whole
                        continue
                    if byte == 0xF0:
                        self.sysex = bytearray([0xF0])
                        continue
                    self.running = byte
            size = 1 if self.running & 0xE0 == 0xC0 else 2
            yield bytes([self.running]) + packet[i:i + size]
            i += size


def kind_of(message):
    if message[:5] == OURS:
        return KINDS.get(message[5], f"{message[5]:02X}")
    return "CLOCK" if message[0] == 0xF8 else "TRANSPORT" if message[0] >= 0xF0 else "NOTE/CC"


def hello(state):
    elite, any_session = 3, 11
    return OURS + bytes([0x41, elite, any_session, 0, state, 0xF7])


def main():
    ask = argparse.ArgumentParser(description="Play a script into the MC-420 as its Bluetooth keyboard and count what comes back. Token in LAB_TOKEN.")
    ask.add_argument("--port", type=int, default=9402)
    ask.add_argument("--name", default="SMK-37 Lab")
    ask.add_argument("--interval", type=int, default=6)
    ask.add_argument("--mtu", type=int, default=247)
    ask.add_argument("--state", type=int, default=1, help="HELLO state bits, docs/SMK37-LINK.md")
    ask.add_argument("--seconds", type=float, default=10)
    ask.add_argument("--log", help="write every message as: microseconds, hex")
    ask.add_argument("script", nargs="?", help="lines of: milliseconds, hex bytes; - for standard input")
    a = ask.parse_args()
    link = LabLink(a.port, os.environ.get("LAB_TOKEN", ""), a.name, a.interval, a.mtu)
    events = []
    if a.script:
        with (sys.stdin if a.script == "-" else open(a.script)) as lines:
            events = sorted((float(at) * 1000, bytes.fromhex("".join(rest))) for at, *rest in (l.split() for l in lines if l.strip()))
    log = open(a.log, "w") if a.log else None
    counts, sizes = collections.Counter(), collections.Counter()
    first_answer = []
    waits_for_answer = None
    start = micros()
    next_mode = 0
    while (now := micros() - start) < a.seconds * 1e6:
        if now >= next_mode:
            link.send(hello(a.state))
            next_mode = now + 1000000
        while events and events[0][0] <= now:
            _, midi = events.pop(0)
            link.send(midi)
            waits_for_answer = micros()
        until = min([next_mode, a.seconds * 1e6] + [e[0] for e in events[:1]])
        for at, message in link.receive(max(0, (until - (micros() - start)) / 1e6)):
            kind = kind_of(message)
            counts[kind] += 1
            sizes[kind] += len(message)
            if waits_for_answer and kind in ("STATES", "LOOP", "HOLD", "VALUES"):
                first_answer.append(at - waits_for_answer)
                waits_for_answer = None
            if log:
                log.write(f"{at - start} {message.hex()}\n")
    answers = sorted(first_answer)
    print(json.dumps({"seconds": a.seconds, "packets": link.packets, "packet_bytes": link.packet_bytes, "messages": dict(counts), "bytes": dict(sizes),
                      "answer_ms": {"count": len(answers), "median": answers[len(answers) // 2] / 1000, "worst": answers[-1] / 1000} if answers else None}))


if __name__ == "__main__":
    main()
