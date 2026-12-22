import os
import socket
import time


class RealClock:
    virtual = False

    def __init__(self, fifo_path):
        self.fifo = os.open(fifo_path, os.O_RDWR | os.O_NONBLOCK)

    def now(self):
        return time.monotonic()

    def now_ns(self):
        return time.monotonic_ns()

    def sleep(self, seconds):
        time.sleep(max(0.0, seconds))

    def send(self, data):
        os.write(self.fifo, data)

    def stop_polling(self):
        pass

    def close(self):
        os.close(self.fifo)


class VirtualClock:
    virtual = True

    def __init__(self, path, watched, connect_seconds=60.0):
        self.control = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        limit = time.monotonic() + connect_seconds
        while True:
            try:
                self.control.connect(path)
                break
            except OSError:
                if time.monotonic() > limit:
                    raise
                time.sleep(0.05)
        self.replies = self.control.makefile('r')
        self.watched = watched
        self.watched.setblocking(False)
        self.poller = None
        self.outstanding = False
        self.missed = 0
        self.ns = 0
        self.why = ''
        socket.send_fds(self.control, [b'hello\n'], [watched.fileno()])
        self.reply()

    def reply(self):
        line = self.replies.readline().split()
        if len(line) < 2 or line[0] != 'now':
            raise EOFError('the virtual clock closed: %r' % line)
        self.ns, self.why = int(line[1]), line[2] if len(line) > 2 else ''

    def order(self, line):
        self.control.sendall(line.encode() + b'\n')
        self.reply()

    def every(self, seconds, request, address, on_reply):
        self.poller = [self.ns, int(round(seconds * 1e9)), request, address, on_reply]

    def stop_polling(self):
        self.poller = None

    def now(self):
        return self.ns * 1e-9

    def now_ns(self):
        return self.ns

    def take_replies(self):
        while True:
            try:
                data = self.watched.recv(65535)
            except BlockingIOError:
                return
            self.outstanding = False
            if self.poller:
                self.poller[4](data)

    def sleep_until_ns(self, at):
        while self.ns < at:
            self.order(('wait %d' if self.outstanding else 'sleep %d') % at)
            if self.why == 'ready':
                self.take_replies()

    def sleep(self, seconds):
        target = self.ns + int(round(max(0.0, seconds) * 1e9))
        while self.poller and self.poller[0] <= target:
            self.sleep_until_ns(self.poller[0])
            self.take_replies()
            if not self.poller:
                break
            self.poller[0] += self.poller[1]
            self.missed += self.outstanding
            self.watched.sendto(self.poller[2], self.poller[3])
            self.outstanding = True
        self.sleep_until_ns(target)

    def send(self, data):
        self.control.sendall(b'midi ' + bytes(data).hex().encode() + b'\n')

    def close(self):
        self.control.sendall(b'bye\n')
        self.control.close()


def clock_for(out, watched):
    path = os.environ.get('KO_VIRTUAL_SOCKET')
    if os.environ.get('KO_VIRTUAL') == '1' and path:
        return VirtualClock(path, watched)
    return RealClock(out + '/apc.fifo')
