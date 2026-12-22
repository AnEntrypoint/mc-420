import hashlib
import json
import os
import sys
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor


def raw_url(entry):
    return "https://raw.githubusercontent.com/{}/{}/{}".format(entry["repo"], entry["commit"], urllib.parse.quote(entry["path"]))


def page_url(entry):
    return "https://github.com/{}/blob/{}/{}".format(entry["repo"], entry["commit"], urllib.parse.quote(entry["path"]))


def fetch_one(source_id, entry, downloads_root):
    target_dir = os.path.join(downloads_root, source_id)
    target = os.path.join(target_dir, os.path.basename(entry["path"]))
    if os.path.isfile(target) and os.path.getsize(target) == entry["bytes"]:
        return target, "cached"
    os.makedirs(target_dir, exist_ok=True)
    unexpected = [name for name in os.listdir(target_dir) if name != os.path.basename(entry["path"])]
    if unexpected:
        raise RuntimeError("{} holds unexpected files {}".format(target_dir, unexpected))
    request = urllib.request.Request(raw_url(entry), headers={"User-Agent": "factory-kit-fetch"})
    with urllib.request.urlopen(request, timeout=120) as response:
        payload = response.read()
    if len(payload) != entry["bytes"]:
        raise RuntimeError("{} size {} expected {}".format(source_id, len(payload), entry["bytes"]))
    with open(target, "wb") as handle:
        handle.write(payload)
    return target, "fetched"


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        digest.update(handle.read())
    return digest.hexdigest()


def main(manifest_path, downloads_root):
    with open(manifest_path) as handle:
        manifest = json.load(handle)
    changed = False
    with ThreadPoolExecutor(max_workers=8) as pool:
        results = dict(zip(sorted(manifest), pool.map(lambda source_id: fetch_one(source_id, manifest[source_id], downloads_root), sorted(manifest))))
    for source_id, entry in sorted(manifest.items()):
        path, state = results[source_id]
        digest = sha256_of(path)
        if entry.get("sha256") not in (None, digest):
            raise RuntimeError("{} sha256 {} expected {}".format(source_id, digest, entry["sha256"]))
        if entry.get("sha256") is None or entry.get("url") != page_url(entry):
            entry["sha256"] = digest
            entry["url"] = page_url(entry)
            changed = True
        print(state, source_id, digest[:12], flush=True)
    if changed:
        with open(manifest_path, "w") as handle:
            json.dump(manifest, handle, indent=2, sort_keys=True)
            handle.write("\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
