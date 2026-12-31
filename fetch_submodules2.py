#!/usr/bin/env python3
"""Second pass: fetch the submodules the first pass could not get, with their real upstream refs."""
import pathlib
import subprocess

ROOT = pathlib.Path('/root/UniXNU/out/feeds/mu_basecore-8f10084c')

TARGETS = [
    ('SecurityPkg/DeviceSecurity/SpdmLib/libspdm', 'microsoft/libspdm', ['main', 'master']),
    ('MdePkg/Library/BaseFdtLib/libfdt', 'devicetree-org/libfdt', ['main', 'master']),
    ('MdeModulePkg/Universal/RegularExpressionDxe/oniguruma', 'kkos/oniguruma', ['master', 'v6.9.8']),
    ('UnitTestFrameworkPkg/Library/GoogleTestLib/googletest', 'google/googletest', ['main', 'v1.14.0']),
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
        if subprocess.run(['curl', '-fL', '--retry', '2', '--connect-timeout', '20', '-o', '/tmp/sub2.tgz',
                           f'https://codeload.github.com/{slug}/tar.gz/{ref}'], capture_output=True).returncode:
            continue
        if subprocess.run(['tar', 'xzf', '/tmp/sub2.tgz', '-C', str(directory), '--strip-components=1'],
                          capture_output=True).returncode == 0:
            print(f'{relative} <- {slug}@{ref}')
            done = True
            break
    if not done:
        print(f'FAILED {relative} ({slug})')
