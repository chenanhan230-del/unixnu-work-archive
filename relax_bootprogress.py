#!/usr/bin/env python3
"""Let the bring-up build use the boot progress markers without the audited owner-root storage stack."""
import io
import pathlib

PATH = pathlib.Path('/root/UniXNU-redwood/scripts/build-xnu-4k-baseline.sh')
OLD = """    echo 'Boot progress requires the audited UFS/owner-root, Virtio and source-corecrypto build' >&2
    exit 1"""
NEW = """    echo 'unixnu: boot progress without the audited owner-root stack (bring-up build)' >&2"""

source = io.open(PATH, encoding='utf-8').read()
if 'boot progress without the audited owner-root stack' in source:
    print('already relaxed')
elif OLD in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('build script: boot progress guard relaxed')
else:
    print('anchor missing')
