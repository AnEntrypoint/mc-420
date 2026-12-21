import argparse
import hashlib
import io
import os
import re
import tarfile

CONF = './etc/aloop.conf'
BINARY = './opt/aloop/aloop'


def set_keys(text, pairs):
    lines = text.split('\n')
    for key, value in pairs:
        pattern = re.compile(r'^\s*' + re.escape(key) + r'\s*=')
        hits = [i for i, line in enumerate(lines) if pattern.match(line)]
        if hits:
            for i in hits:
                lines[i] = key + ' = ' + value
        else:
            at = next((i + 1 for i, line in enumerate(lines) if line.strip() == '[audio]'), len(lines))
            lines.insert(at, key + ' = ' + value)
    return '\n'.join(lines)


def main():
    p = argparse.ArgumentParser(description='Rewrite aloop.conf keys or the aloop binary inside a served apkovl, keeping every member\'s mode and owner.')
    p.add_argument('archive')
    p.add_argument('--set', action='append', default=[], metavar='KEY=VALUE')
    p.add_argument('--binary')
    a = p.parse_args()
    pairs = [tuple(s.split('=', 1)) for s in a.set]
    payload = open(a.binary, 'rb').read() if a.binary else None
    with tarfile.open(a.archive, 'r:gz') as src:
        members = [(m, src.extractfile(m).read() if m.isfile() else None) for m in src.getmembers()]
    tmp = a.archive + '.swap'
    swapped = {'conf': 0, 'binary': 0}
    with tarfile.open(tmp, 'w:gz') as dst:
        for m, data in members:
            if m.isfile() and m.name == CONF and pairs:
                data = set_keys(data.decode(), pairs).encode()
                swapped['conf'] += 1
            if m.isfile() and m.name == BINARY and payload is not None:
                data = payload
                swapped['binary'] += 1
            if data is not None:
                m.size = len(data)
                dst.addfile(m, io.BytesIO(data))
            else:
                dst.addfile(m)
    os.chmod(tmp, os.stat(a.archive).st_mode)
    os.replace(tmp, a.archive)
    with tarfile.open(a.archive, 'r:gz') as check:
        conf = check.extractfile(CONF).read().decode()
        binary = [check.extractfile(m).read() for m in check.getmembers() if m.name == BINARY][-1]
    for key, _ in pairs:
        print('conf:', next(line for line in conf.split('\n') if re.match(r'^\s*' + re.escape(key) + r'\s*=', line)))
    print('binary sha256:', hashlib.sha256(binary).hexdigest()[:16], 'members swapped:', swapped)


main()
