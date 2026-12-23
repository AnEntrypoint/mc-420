import gzip
import hashlib
import importlib.util
import io
import os
import random
import subprocess
import sys
import tarfile
import tempfile

TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../tools/netboot/image-patch.py')
loaded = importlib.util.spec_from_file_location('image_patch', TOOL)
image_patch = importlib.util.module_from_spec(loaded)
loaded.loader.exec_module(image_patch)

dice = random.Random(49)
failures = 0


def check(ok, what):
    global failures
    print('%s %s' % ('PASS' if ok else 'FAIL', what))
    failures += not ok


def noise(size):
    return dice.getrandbits(8 * size).to_bytes(size, 'little')


def program(size):
    words = [noise(6) for _ in range(900)]
    return b''.join(dice.choice(words) for _ in range(size // 6))


def changed(data):
    out = bytearray(data)
    for _ in range(40):
        at = dice.randrange(len(out) - 8)
        out[at:at + 8] = noise(8)
    return bytes(out[:5000]) + noise(300) + bytes(out[5000:])


def squashfs(*files):
    head = bytearray(96)
    head[:4] = b'hsqs'
    head[20:22] = (6).to_bytes(2, 'little')
    blocks = [data[at:at + 131072] for data in files for at in range(0, len(data), 131072)]
    return bytes(head) + b''.join(image_patch.block_packed(b) for b in blocks) + noise(500)


def tar_bytes(files):
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode='w') as tar:
        for name, data in files:
            entry = tarfile.TarInfo(name)
            entry.size = len(data)
            entry.mtime = 1798000000
            tar.addfile(entry, io.BytesIO(data))
    return out.getvalue()


def gzipped(data, name=None):
    ran = subprocess.run(['gzip', '-n', '-6'], input=data, stdout=subprocess.PIPE, check=True).stdout
    return ran if name is None else ran[:3] + b'\x08' + ran[4:10] + name + b'\0' + ran[10:]


def image(kernel, foreign_gzip, app, library):
    overlay = gzipped(tar_bytes([('opt/aloop/aloop', app)]), b'nbovl.tar')
    return gzipped(tar_bytes([('boot/vmlinuz', kernel), ('boot/initramfs', foreign_gzip), ('aloop.apkovl.tar.gz', overlay), ('aloop-root.sqfs', squashfs(library, app))]))


def run(*arguments):
    return subprocess.run([sys.executable, '-I', TOOL, *arguments], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def put(path, data):
    with open(path, 'wb') as f:
        f.write(data)
    return path


def bytes_of(path):
    with open(path, 'rb') as f:
        return f.read()


with tempfile.TemporaryDirectory() as folder:
    at = lambda name: os.path.join(folder, name)
    kernel, library, app = noise(1500000), program(900000), program(1200000)
    initramfs = gzip.compress(program(300000), 3, mtime=0)
    newer_initramfs = gzip.compress(program(300000), 3, mtime=0)
    old = put(at('old.tar.gz'), image(kernel, initramfs, app, library))
    new = put(at('new.tar.gz'), image(kernel, newer_initramfs, changed(app), library))
    other = put(at('other.tar.gz'), image(kernel, initramfs, changed(app), library))

    made = run('make', old, new, at('patch'), 'a' * 40, 'b' * 40)
    check(made.returncode == 0, 'a patch is made ' + made.stdout.strip())
    manifest, body = image_patch.read_patch(at('patch'))
    kinds = [p[0] for p in manifest['pieces']]
    check('gzip' in kinds and 'zstd' in kinds, 'the overlay and the changed blocks of the root are opened')
    check(kinds.count('zstd') < len(library) // 131072 + len(app) // 131072, 'blocks that did not change stay closed')
    check(manifest['old']['sha256'] == hashlib.sha256(bytes_of(old)).hexdigest() and manifest['new']['sha256'] == hashlib.sha256(bytes_of(new)).hexdigest(), 'the patch names both checksums')
    room = len(newer_initramfs) + 60000
    check(os.path.getsize(at('patch')) < room, 'the patch holds the change and not the image: %d bytes of %d' % (os.path.getsize(at('patch')), os.path.getsize(new)))

    applied = run('apply', old, at('patch'), at('rebuilt.tar.gz'))
    check(applied.returncode == 0 and bytes_of(at('rebuilt.tar.gz')) == bytes_of(new), 'the rebuilt image is the new one, byte for byte')

    refused = run('apply', other, at('patch'), at('never.tar.gz'))
    check(refused.returncode == 1 and 'not the image this patch starts from' in refused.stdout and not os.path.exists(at('never.tar.gz')), 'another base is refused and nothing is written')

    whole = bytes_of(at('patch'))
    for name, damaged in (('a changed byte', whole[:-2000] + bytes([whole[-2000] ^ 1]) + whole[-1999:]), ('a short download', whole[:-1000]), ('a page instead of a patch', b'<html>' * 400), ('an empty file', b'')):
        put(at('damaged'), damaged)
        refused = run('apply', old, at('damaged'), at('never.tar.gz'))
        check(refused.returncode == 1 and 'REFUSED' in refused.stdout and 'Traceback' not in refused.stdout and not os.path.exists(at('never.tar.gz')), name + ' is refused and nothing is written')
    check(sorted(os.listdir(folder)) == ['damaged', 'new.tar.gz', 'old.tar.gz', 'other.tar.gz', 'patch', 'rebuilt.tar.gz'], 'no scratch files are left')

print('image-patch: %s' % ('FAIL' if failures else 'PASS'))
sys.exit(1 if failures else 0)
