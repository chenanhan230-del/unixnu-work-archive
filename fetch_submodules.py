#!/usr/bin/env python3
"""Populate the missing submodules of an EDK2 tree from codeload tarballs (git fetch is flaky here)."""
import pathlib
import subprocess
import sys

ROOTS = [
    pathlib.Path('/root/UniXNU/out/feeds/mu_basecore-8f10084c'),
    pathlib.Path('/root/uefi-work/Mu-Silicium'),
]


def submodules(root):
    path = root / '.gitmodules'
    if not path.is_file():
        return []
    entries, current = [], {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith('[submodule'):
            if current:
                entries.append(current)
            current = {}
        elif '=' in line:
            key, _, value = line.partition('=')
            current[key.strip()] = value.strip()
    if current:
        entries.append(current)
    return [(root / e['path'], e.get('url'), e.get('branch')) for e in entries if 'path' in e and 'url' in e]


def is_populated(directory):
    try:
        return any(directory.iterdir())
    except (FileNotFoundError, NotADirectoryError):
        return False


def fetch(directory, url, branch):
    if not url.startswith('https://github.com/'):
        return False
    slug = url[len('https://github.com/'):]
    if slug.endswith('.git'):
        slug = slug[:-4]
    refs = [branch] if branch and '/' in branch or (branch and len(branch) == 40) else []
    refs = [r for r in refs if r] + ['main', 'master']
    directory.mkdir(parents=True, exist_ok=True)
    for ref in refs:
        archive = '/tmp/submodule.tgz'
        command = ['curl', '-fL', '--retry', '2', '--connect-timeout', '20', '-o', archive,
                   f'https://codeload.github.com/{slug}/tar.gz/{ref}']
        if subprocess.run(command, capture_output=True).returncode != 0:
            continue
        if subprocess.run(['tar', 'xzf', archive, '-C', str(directory), '--strip-components=1'],
                          capture_output=True).returncode == 0:
            print(f'  {directory} <- {slug}@{ref}')
            return True
    return False


def main():
    for root in ROOTS:
        print(f'== {root}')
        for directory, url, branch in submodules(root):
            if is_populated(directory):
                continue
            print(f'  missing {directory.relative_to(root)}')
            fetch(directory, url, branch)


if __name__ == '__main__':
    sys.exit(main())
