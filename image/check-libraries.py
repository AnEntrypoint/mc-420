#!/usr/bin/env python3
import os
import struct
import sys

PT_DYNAMIC, PT_INTERP, PT_LOAD = 2, 3, 1
DT_NEEDED, DT_STRTAB, DT_SONAME, DT_RPATH, DT_RUNPATH = 1, 5, 14, 15, 29
DEFAULT_PATH = '/lib:/usr/local/lib:/usr/lib'
MACHINES = {183: 'aarch64', 62: 'x86-64'}


def inside(root, path):
    parts = [p for p in path.split('/') if p and p != '.']
    here, links = [], 0
    while parts:
        part = parts.pop(0)
        if part == '..':
            here = here[:-1]
            continue
        full = os.path.join(root, *here, part)
        if os.path.islink(full):
            links += 1
            if links > 40:
                return None
            target = os.readlink(full)
            if target.startswith('/'):
                here = []
            parts = [p for p in target.split('/') if p and p != '.'] + parts
            continue
        here.append(part)
    full = os.path.join(root, *here)
    return full if os.path.isfile(full) else None


def elf(path):
    with open(path, 'rb') as f:
        if f.read(4) != b'\x7fELF':
            return None
        f.seek(0)
        data = f.read()
    if data[4] != 2 or data[5] != 1:
        return {'machine': None, 'needed': [], 'search': [], 'interpreter': None}
    machine = struct.unpack_from('<H', data, 18)[0]
    table = struct.unpack_from('<Q', data, 32)[0]
    size, count = struct.unpack_from('<HH', data, 54)
    segments = [struct.unpack_from('<IIQQQQQQ', data, table + i * size) for i in range(count)]

    def text(at):
        return data[at:data.index(b'\0', at)].decode('utf-8', 'replace')

    interpreter = next((text(s[2]) for s in segments if s[0] == PT_INTERP), None)
    tags = []
    for s in segments:
        if s[0] == PT_DYNAMIC:
            for at in range(s[2], s[2] + s[5], 16):
                tag, value = struct.unpack_from('<qQ', data, at)
                if tag == 0:
                    break
                tags.append((tag, value))
    strings = next((v for t, v in tags if t == DT_STRTAB), None)
    if strings is not None:
        strings = next(s[2] + strings - s[3] for s in segments if s[0] == PT_LOAD and s[3] <= strings < s[3] + s[5])
    named = lambda wanted: [text(strings + v) for t, v in tags if t == wanted]
    search = [d for p in named(DT_RUNPATH) or named(DT_RPATH) for d in p.split(':') if d]
    return {'machine': machine, 'needed': named(DT_NEEDED), 'search': search, 'interpreter': interpreter}


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: check-libraries.py <unpacked root of the image>')
    root = os.path.realpath(sys.argv[1])
    default = DEFAULT_PATH
    for name in os.listdir(os.path.join(root, 'etc')) if os.path.isdir(os.path.join(root, 'etc')) else []:
        if name.startswith('ld-musl-') and name.endswith('.path'):
            with open(os.path.join(root, 'etc', name)) as f:
                default = f.read().replace('\n', ':')
    programs, needs, missing = 0, 0, []
    for top, dirs, names in os.walk(root):
        dirs.sort()
        for name in sorted(names):
            path = os.path.join(top, name)
            if name.endswith('.ko') or os.path.islink(path) or not os.path.isfile(path):
                continue
            found = elf(path)
            if found is None:
                continue
            programs += 1
            shown = '/' + os.path.relpath(path, root)
            if found['machine'] not in MACHINES:
                missing.append('%s is not a 64-bit program the check can read' % shown)
                continue
            origin = os.path.dirname(shown)
            search = [d.replace('$ORIGIN', origin).replace('${ORIGIN}', origin) for d in found['search']] + default.split(':')
            if found['interpreter'] and not inside(root, found['interpreter']):
                missing.append('%s needs the loader %s, which the image lacks' % (shown, found['interpreter']))
            for need in found['needed']:
                needs += 1
                places = [need] if '/' in need else [d + '/' + need for d in search if d]
                there = [p for p in (inside(root, place) for place in places) if p]
                kinds = [elf(p) for p in there]
                if not there:
                    missing.append('%s needs %s, which the image lacks' % (shown, need))
                elif not any(k and k['machine'] == found['machine'] for k in kinds):
                    missing.append('%s needs %s, and the one in the image is not for %s' % (shown, need, MACHINES[found['machine']]))
    aloop = os.path.join(root, 'opt/aloop/aloop')
    if os.path.isfile(aloop) and os.path.getsize(aloop) and elf(aloop) is None:
        missing.append('/opt/aloop/aloop is not a program')
    for m in missing:
        print(m)
    if not missing:
        print('%d programs and libraries find all %d libraries they need' % (programs, needs))
    return 1 if missing else 0


sys.exit(main())
