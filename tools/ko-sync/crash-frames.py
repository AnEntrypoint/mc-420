#!/usr/bin/env python3
import re
import subprocess
import sys

FRAME = re.compile(r'^\s+#(\d+) (\w+) (0x[0-9a-f]+) (\S+)\+(0x[0-9a-f]+)$')
HEADLINE = '[vclock] signal '


def load_segments(path):
    try:
        text = subprocess.run(['readelf', '-lW', path], capture_output=True, text=True, timeout=60).stdout
    except (OSError, subprocess.TimeoutExpired):
        return []
    segments = []
    for line in text.splitlines():
        part = line.split()
        if part[:1] == ['LOAD'] and len(part) >= 6:
            segments.append((int(part[1], 16), int(part[2], 16), int(part[4], 16)))
    return segments


def name_of(path, offset, segments):
    address = offset
    for file_offset, vaddr, size in segments:
        if file_offset <= offset < file_offset + size:
            address = offset - file_offset + vaddr
    try:
        found = subprocess.run(['addr2line', '-C', '-f', '-i', '-p', '-e', path, hex(address)], capture_output=True, text=True, timeout=60).stdout.strip()
    except (OSError, subprocess.TimeoutExpired):
        found = ''
    return ' / '.join(l.strip() for l in found.splitlines()) if found and not found.startswith('??') else '%s+%s' % (path, hex(offset))


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: tools/ko-sync/crash-frames.py <aloop.log>')
    try:
        lines = open(sys.argv[1], errors='replace').read().splitlines()
    except OSError:
        return 0
    starts = [i for i, l in enumerate(lines) if l.startswith(HEADLINE)]
    if not starts:
        return 0
    segments = {}
    for start in starts:
        print(lines[start])
        for line in lines[start + 1:]:
            frame = FRAME.match(line)
            if not frame:
                break
            number, kind, _, path, offset = frame.groups()
            if path not in segments:
                segments[path] = load_segments(path)
            print('  #%s %s %s' % (number, kind, name_of(path, int(offset, 16), segments[path])))
    return 1


if __name__ == '__main__':
    sys.exit(main())
