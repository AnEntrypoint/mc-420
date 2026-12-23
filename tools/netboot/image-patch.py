#!/usr/bin/env python3
import ctypes
import ctypes.util
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zlib

MAGIC = b'MC420PATCH1\n'
GZIP_START = b'\x1f\x8b\x08'
SQUASHFS_START = b'hsqs'
SQUASHFS_COMPRESSION_AT = 20
SQUASHFS_ZSTD = 6
ZSTD_START = b'\x28\xb5\x2f\xfd'
BLOCK_LEVEL = 19
LARGEST_BLOCK = 1 << 20
GZIP_LEVELS = (6, 9)
DIFFERENCE_LEVEL = 19
SMALLEST_WINDOW_LOG = 27
LARGEST_WINDOW_LOG = 31 if sys.maxsize > 1 << 32 else 30
LEVEL, WINDOW, LONG_DISTANCE, CHECKSUM, WORKERS, LARGEST_WINDOW = 100, 101, 160, 201, 400, 100
USAGE = 'usage: image-patch.py make <old.tar.gz> <new.tar.gz> <patch> <commit of old> <commit of new>\n       image-patch.py apply <old.tar.gz> <patch> <new.tar.gz>\n       image-patch.py show <patch>'


class Refused(Exception):
    pass


def libzstd():
    lib = ctypes.CDLL(ctypes.util.find_library('zstd') or 'libzstd.so.1')
    for name in ('ZSTD_findFrameCompressedSize', 'ZSTD_compressBound', 'ZSTD_compress', 'ZSTD_decompress'):
        getattr(lib, name).restype = ctypes.c_size_t
    for name in ('ZSTD_CCtx_setParameter', 'ZSTD_DCtx_setParameter'):
        getattr(lib, name).restype = ctypes.c_size_t
        getattr(lib, name).argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    for name in ('ZSTD_CCtx_refPrefix', 'ZSTD_DCtx_refPrefix'):
        getattr(lib, name).restype = ctypes.c_size_t
        getattr(lib, name).argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
    for name in ('ZSTD_compress2', 'ZSTD_decompressDCtx'):
        getattr(lib, name).restype = ctypes.c_size_t
        getattr(lib, name).argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    for name in ('ZSTD_createCCtx', 'ZSTD_createDCtx'):
        getattr(lib, name).restype = ctypes.c_void_p
        getattr(lib, name).argtypes = []
    for name in ('ZSTD_freeCCtx', 'ZSTD_freeDCtx'):
        getattr(lib, name).restype = ctypes.c_size_t
        getattr(lib, name).argtypes = [ctypes.c_void_p]
    lib.ZSTD_getErrorName.restype = ctypes.c_char_p
    lib.ZSTD_getErrorName.argtypes = [ctypes.c_size_t]
    lib.ZSTD_isError.restype = ctypes.c_uint
    lib.ZSTD_isError.argtypes = [ctypes.c_size_t]
    lib.ZSTD_getFrameContentSize.restype = ctypes.c_ulonglong
    lib.ZSTD_findFrameCompressedSize.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
    lib.ZSTD_getFrameContentSize.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
    lib.ZSTD_compressBound.argtypes = [ctypes.c_size_t]
    lib.ZSTD_compress.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int]
    lib.ZSTD_decompress.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    return lib


ZSTD = libzstd()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def block_packed(raw):
    room = ZSTD.ZSTD_compressBound(len(raw))
    out = ctypes.create_string_buffer(room)
    size = ZSTD.ZSTD_compress(out, room, raw, len(raw), BLOCK_LEVEL)
    if ZSTD.ZSTD_isError(size):
        raise Refused('zstd cannot pack a block')
    return out.raw[:size]


def block_at(data, at):
    head = data[at:at + LARGEST_BLOCK]
    size = ZSTD.ZSTD_findFrameCompressedSize(head, len(head))
    if ZSTD.ZSTD_isError(size):
        return None
    raw_size = ZSTD.ZSTD_getFrameContentSize(head, len(head))
    if not 0 < raw_size <= LARGEST_BLOCK:
        return None
    out = ctypes.create_string_buffer(raw_size)
    if ZSTD.ZSTD_decompress(out, raw_size, head, size) != raw_size:
        return None
    return data[at:at + size], out.raw


def blocks(data):
    at = data.find(ZSTD_START)
    while at >= 0:
        found = block_at(data, at)
        if found:
            yield (at,) + found
        at = data.find(ZSTD_START, at + (len(found[0]) if found else 1))


def gzip_head(data):
    flags, at = data[3], 10
    if flags & 4:
        at += 2 + struct.unpack('<H', data[at:at + 2])[0]
    for named in (8, 16):
        if flags & named:
            at = data.index(b'\0', at) + 1
    return data[:at + (2 if flags & 2 else 0)]


def gunzipped(data):
    stream = zlib.decompressobj(31)
    try:
        raw = stream.decompress(data)
    except zlib.error:
        return None
    return raw if stream.eof and not stream.unused_data else None


def gzip_packed(raw, level):
    return subprocess.run(['gzip', '-n', '-%d' % level], input=raw, stdout=subprocess.PIPE, check=True).stdout[10:]


def gzip_level_of(data, raw):
    body = data[len(gzip_head(data)):]
    return next((level for level in GZIP_LEVELS if gzip_packed(raw, level) == body), None)


def is_block_squashfs(data):
    return data[:4] == SQUASHFS_START and struct.unpack('<H', data[SQUASHFS_COMPRESSION_AT:SQUASHFS_COMPRESSION_AT + 2])[0] == SQUASHFS_ZSTD


def members(tar_path):
    with tarfile.open(tar_path, 'r:') as tar:
        return [(m.offset_data, m.size) for m in tar if m.isreg() and m.size]


def tar_of(path):
    with open(path, 'rb') as f:
        packed = f.read()
    raw = gunzipped(packed)
    if raw is None:
        raise Refused('%s is not one whole gzip file' % path)
    return packed, raw


def written(path, *parts):
    with open(path, 'wb') as f:
        for part in parts:
            f.write(part)
    return path


def reference(tar, scratch):
    opened, seen = [tar], set()
    for at, size in members(written(os.path.join(scratch, 'old.tar'), tar)):
        data = tar[at:at + size]
        if data[:3] == GZIP_START:
            raw = gunzipped(data)
            if raw is not None:
                opened.append(raw)
        elif is_block_squashfs(data):
            for _, packed, raw in blocks(data):
                seen.add(sha256(packed))
                opened.append(raw)
    return opened, seen


def opened_target(tar, known_members, known_blocks, scratch):
    pieces, stream, done = [], [], 0

    def keep(upto):
        nonlocal done
        if upto > done:
            pieces.append(['as is', upto - done])
            stream.append(tar[done:upto])
        done = upto

    for at, size in members(written(os.path.join(scratch, 'new.tar'), tar)):
        data = tar[at:at + size]
        if sha256(data) in known_members:
            continue
        if data[:3] == GZIP_START:
            raw = gunzipped(data)
            level = gzip_level_of(data, raw) if raw is not None else None
            if level:
                keep(at)
                pieces.append(['gzip', len(raw), level, gzip_head(data).hex()])
                stream.append(raw)
                done = at + size
        elif is_block_squashfs(data):
            for start, packed, raw in blocks(data):
                if sha256(packed) in known_blocks or block_packed(raw) != packed:
                    continue
                keep(at + start)
                pieces.append(['zstd', len(raw)])
                stream.append(raw)
                done = at + start + len(packed)
    keep(len(tar))
    return pieces, stream


def repacked(pieces, stream):
    at, out = 0, []
    for kind, size, *how in pieces:
        raw = stream[at:at + size]
        at += size
        if kind == 'as is':
            out.append(raw)
        elif kind == 'zstd':
            out.append(block_packed(raw))
        elif kind == 'gzip':
            out += [bytes.fromhex(how[1]), gzip_packed(raw, how[0])]
        else:
            raise Refused('unknown piece %r' % kind)
    if at != len(stream):
        raise Refused('the pieces do not cover the stream')
    return b''.join(out)


def checked(size):
    if ZSTD.ZSTD_isError(size):
        raise Refused('zstd: ' + ZSTD.ZSTD_getErrorName(size).decode())
    return size


def difference_of(base, target):
    context = ctypes.c_void_p(ZSTD.ZSTD_createCCtx())
    try:
        window = max(SMALLEST_WINDOW_LOG, max(len(base), len(target)).bit_length())
        for parameter, value in ((LEVEL, DIFFERENCE_LEVEL), (WINDOW, window), (LONG_DISTANCE, 1), (CHECKSUM, 1)):
            checked(ZSTD.ZSTD_CCtx_setParameter(context, parameter, value))
        ZSTD.ZSTD_CCtx_setParameter(context, WORKERS, os.cpu_count() or 1)
        checked(ZSTD.ZSTD_CCtx_refPrefix(context, base, len(base)))
        room = ZSTD.ZSTD_compressBound(len(target))
        out = ctypes.create_string_buffer(room)
        size = checked(ZSTD.ZSTD_compress2(context, out, room, target, len(target)))
        return out.raw[:size]
    finally:
        ZSTD.ZSTD_freeCCtx(context)


def target_of(base, difference, size):
    context = ctypes.c_void_p(ZSTD.ZSTD_createDCtx())
    try:
        checked(ZSTD.ZSTD_DCtx_setParameter(context, LARGEST_WINDOW, LARGEST_WINDOW_LOG))
        checked(ZSTD.ZSTD_DCtx_refPrefix(context, base, len(base)))
        out = ctypes.create_string_buffer(size)
        if checked(ZSTD.ZSTD_decompressDCtx(context, out, size, difference, len(difference))) != size:
            raise Refused('the difference ends early')
        return out.raw
    finally:
        ZSTD.ZSTD_freeDCtx(context)


def make(old_path, new_path, patch_path, old_commit, new_commit):
    old_packed, old_tar = tar_of(old_path)
    new_packed, new_tar = tar_of(new_path)
    level = gzip_level_of(new_packed, new_tar)
    if not level:
        raise Refused('gzip here does not give the bytes of %s back' % new_path)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(patch_path))) as scratch:
        opened, known_blocks = reference(old_tar, scratch)
        known_members = {sha256(old_tar[at:at + size]) for at, size in members(os.path.join(scratch, 'old.tar'))}
        pieces, stream = opened_target(new_tar, known_members, known_blocks, scratch)
    body = difference_of(b''.join(opened), b''.join(stream))
    manifest = {
        'old': {'commit': old_commit, 'sha256': sha256(old_packed), 'bytes': len(old_packed)},
        'new': {'commit': new_commit, 'sha256': sha256(new_packed), 'bytes': len(new_packed)},
        'gzip': [level, gzip_head(new_packed).hex()],
        'pieces': pieces,
    }
    head = zlib.compress(json.dumps(manifest, separators=(',', ':')).encode(), 9)
    written(patch_path, MAGIC, struct.pack('<I', len(head)), head, body)


def read_patch(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:len(MAGIC)] != MAGIC:
        raise Refused('%s is not an image patch' % path)
    at = len(MAGIC) + 4
    try:
        size = struct.unpack('<I', data[len(MAGIC):at])[0]
        return json.loads(zlib.decompress(data[at:at + size])), data[at + size:]
    except (struct.error, zlib.error, ValueError) as e:
        raise Refused('%s is damaged: %s' % (path, e))


def apply(old_path, patch_path, new_path):
    manifest, body = read_patch(patch_path)
    old_packed, old_tar = tar_of(old_path)
    if sha256(old_packed) != manifest['old']['sha256']:
        raise Refused('%s is not the image this patch starts from (%s)' % (old_path, manifest['old']['commit'][:8]))
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(new_path))) as scratch:
        opened, _ = reference(old_tar, scratch)
        size = sum(piece[1] for piece in manifest['pieces'])
        tar = repacked(manifest['pieces'], target_of(b''.join(opened), body, size))
        level, head = manifest['gzip']
        packed = bytes.fromhex(head) + gzip_packed(tar, level)
        if sha256(packed) != manifest['new']['sha256']:
            raise Refused('the rebuilt image has another checksum than the pipeline\'s')
        shutil.move(written(os.path.join(scratch, 'new'), packed), new_path)
    return manifest


def main(arguments):
    command, *rest = arguments or ['']
    if command == 'make' and len(rest) == 5:
        make(*rest)
        print('%s: %d bytes for %d' % (rest[2], os.path.getsize(rest[2]), os.path.getsize(rest[1])))
    elif command == 'apply' and len(rest) == 3:
        print('REBUILT %s sha256 %s' % (rest[2], apply(*rest)['new']['sha256']))
    elif command == 'show' and len(rest) == 1:
        manifest, body = read_patch(rest[0])
        print(json.dumps({'old': manifest['old'], 'new': manifest['new'], 'pieces': len(manifest['pieces']), 'difference': len(body)}))
    else:
        print(USAGE, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except (Refused, OSError, subprocess.CalledProcessError) as error:
        print('REFUSED %s' % error, file=sys.stderr)
        sys.exit(1)
