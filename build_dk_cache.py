#!/usr/bin/env python3
"""Build UniXNU's prepare-xnu-source.py caches from local xnu tarballs (no api.github.com)."""
import hashlib, json, pathlib, sys

TREE = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
DRV_TAG = 'xnu-10063.121.3'
TRUST_TAG = 'xnu-8796.101.5'
WORK = pathlib.Path('/root/xnu-tags')


def blob_sha1(data):
    return hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()


def find_root(parent, want):
    for p in (WORK / parent).iterdir():
        if p.is_dir() and (p / want).is_dir():
            return p
    raise SystemExit(f'no dir with {want} under {WORK / parent}')


def entry(path, rel):
    data = path.read_bytes()
    return {'name': rel if '/' in rel else path.name, 'type': 'file', 'sha': blob_sha1(data),
            'download_url': '', 'url': ''}, data


def write_cache(target, items):
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps([i for i, _ in items], indent=2) + '\n')
    print(f'wrote {target} ({len(items)} entries)')


def stash(tag, rel_dir, items):
    base = TREE / '.cache/sources/headers' / tag / rel_dir
    for (e, data) in items:
        dest = base / e['name']
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    print(f'stashed {len(items)} headers under {base}')


root_a = find_root('a', 'iokit/DriverKit')
dk = root_a / 'iokit/DriverKit'
top = [entry(p, p.name) for p in sorted(dk.glob('*.h'))]
crypto = [entry(p, p.name) for p in sorted((dk / 'crypto').glob('*.h'))]
write_cache(TREE / f'.cache/sources/xnu-driverkit-{DRV_TAG[len("xnu-"):]}.json', top)
write_cache(TREE / f'.cache/sources/xnu-driverkit-crypto-{DRV_TAG[len("xnu-"):]}.json', crypto)
stash(DRV_TAG, 'iokit/DriverKit', top)
stash(DRV_TAG, 'iokit/DriverKit/crypto', crypto)

root_b = find_root('b', 'EXTERNAL_HEADERS/TrustCache')
tc = root_b / 'EXTERNAL_HEADERS/TrustCache'
trust = [entry(p, p.name) for p in sorted(tc.glob('*.h'))]
write_cache(TREE / f'.cache/sources/xnu-trustcache-{TRUST_TAG[len("xnu-"):]}.json', trust)
stash(TRUST_TAG, 'EXTERNAL_HEADERS/TrustCache', trust)
print('OK')
