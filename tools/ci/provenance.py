import hashlib
import json
import os
import shlex
import subprocess
import sys
import tarfile

dist, build = sys.argv[1], sys.argv[2]


def git(*args):
    return subprocess.run(['git', *args], check=True, capture_output=True, text=True).stdout


def file_sha256(name):
    digest = hashlib.sha256()
    with open(name, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def flags_sha256():
    with open(os.path.join(build, 'compile_commands.json')) as f:
        entries = json.load(f)
    dropped_after = {'-o', '-c', '-MF', '-MT', '-MQ'}
    commands = set()
    for entry in entries:
        words = shlex.split(entry['command'])
        kept = []
        skip = False
        for word in words[1:]:
            if skip:
                skip = False
            elif word in dropped_after:
                skip = True
            elif word not in ('-MD', '-MMD') and word != entry['file']:
                kept.append(word)
        commands.add(' '.join(kept))
    return hashlib.sha256('\n'.join(sorted(commands)).encode()).hexdigest()


def profile_summary():
    digest = hashlib.sha256()
    count = 0
    with tarfile.open(os.path.join(dist, 'aloop-pgo-profile.tar.gz')) as archive:
        for member in sorted((m for m in archive.getmembers() if m.isfile() and m.name.endswith('.gcda')), key=lambda m: m.name):
            digest.update(member.name.encode() + b'\0' + archive.extractfile(member).read())
            count += 1
    return digest.hexdigest(), count


def build_id():
    notes = subprocess.run(['readelf', '-n', os.path.join(dist, 'aloop')], check=True, capture_output=True, text=True).stdout
    return next(line.split('Build ID:')[1].strip() for line in notes.splitlines() if 'Build ID:' in line)


def read(name):
    with open(os.path.join(build, name)) as f:
        return f.read().strip()


profile_hash, profile_count = profile_summary()
server = os.environ.get('GITHUB_SERVER_URL', '')
repo = os.environ.get('GITHUB_REPOSITORY', '')
run = os.environ.get('GITHUB_RUN_ID', '')
build_record = {
    'commit': git('rev-parse', 'HEAD').strip(),
    'dirty': bool(git('status', '--porcelain', '--untracked-files=no').strip()),
    'compiler': read('gcc-version.txt'),
    'comment': read('comment.txt').splitlines(),
    'flags_sha256': flags_sha256(),
    'pgo_profile_sha256': profile_hash,
    'pgo_profiles': profile_count,
    'build_id': build_id(),
    'aloop_sha256': file_sha256(os.path.join(dist, 'aloop')),
    'ci_image': os.environ.get('CI_IMAGE', ''),
    'run': f'{server}/{repo}/actions/runs/{run}' if run else '',
}
with open(os.path.join(dist, 'aloop.build'), 'w') as f:
    json.dump(build_record, f, indent=2)
    f.write('\n')
print(json.dumps(build_record, indent=2))
