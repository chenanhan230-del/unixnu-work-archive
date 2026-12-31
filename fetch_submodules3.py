#!/usr/bin/env python3
"""Third pass: the two submodules with non-obvious upstreams, using the URLs from .gitmodules."""
import pathlib
import subprocess

ROOT = pathlib.Path('/root/UniXNU/out/feeds/mu_basecore-8f10084c')

TARGETS = [
    ('SecurityPkg/DeviceSecurity/SpdmLib/libspdm', 'DMTF/libspdm', ['main', 'master']),
    ('MdePkg/Library/BaseFdtLib/libfdt', 'devicetree-org/pylibfdt', ['main', 'master']),
]


def populated(directory):
    try:
        return any(directory.iterdir())
    except (FileNotFoundError, NotADirectoryError):
        return False


for relative, slug, refs in TARGETS:
    directory = ROOT / relative
    if populated(directory):
        print(f'have {relative}')
        continue
    directory.mkdir(parents=True, exist_ok=True)
    done = False
    for ref in refs:
        if subprocess.run(['curl', '-fL', '--retry', '1', '--connect-timeout', '25', '--max-time', '240',
                           '-o', '/tmp/sub3.tgz',
                           f'https://codeload.github.com/{slug}/tar.gz/{ref}'], capture_output=True).returncode:
            continue
        if subprocess.run(['tar', 'xzf', '/tmp/sub3.tgz', '-C', str(directory), '--strip-components=1'],
                          capture_output=True).returncode == 0:
            print(f'{relative} <- {slug}@{ref}')
            done = True
            break
    if not done:
        print(f'FAILED {relative} ({slug})')
