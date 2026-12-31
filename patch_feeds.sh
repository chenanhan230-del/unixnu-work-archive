#!/bin/bash
set -u
F=/root/UniXNU/scripts/unixnu/feeds.py
cp -n "$F" "$F.orig"

python3 - "$F" <<'PYEOF'
import io, sys, re
p = sys.argv[1]
src = io.open(p, encoding='utf-8').read()
if 'unixnu_tarball_marker' in src:
    print('already patched')
    sys.exit(0)

helper = '''
# --- local patch: tarball fallback for flaky git fetches -------------------
def unixnu_tarball_marker(directory, target):
    return directory / ('.unixnu-tarball-' + target[:12])


def unixnu_tarball_populate(directory, entry, target):
    """Populate a feed directory from a codeload tarball when git fetch fails."""
    import io as _io, tarfile, urllib.request
    slug = entry['git'].rstrip('/')
    slug = slug.split('github.com/')[-1]
    if slug.endswith('.git'):
        slug = slug[:-4]
    url = 'https://codeload.github.com/%s/tar.gz/%s' % (slug, target)
    log('tarball fallback %s' % url)
    directory.mkdir(parents=True, exist_ok=True)
    data = urllib.request.urlopen(url, timeout=600).read()
    with tarfile.open(fileobj=_io.BytesIO(data), mode='r:gz') as tf:
        root = tf.getmembers()[0].name.split('/')[0]
        tf.extractall(directory)
    inner = directory / root
    if inner.is_dir():
        for child in list(inner.iterdir()):
            dest = directory / child.name
            if dest.exists():
                continue
            child.rename(dest)
        inner.rmdir()
    unixnu_tarball_marker(directory, target).write_text(target + '\\n')
    return directory

'''
src = src.replace('\ndef update_submodules(ctx):', helper + '\ndef update_submodules(ctx):', 1)

# cached check in attach_cached
old = """        if not (directory / '.git').exists():
            continue"""
new = """        if not (directory / '.git').exists():
            if wanted and unixnu_tarball_marker(directory, wanted).is_file():
                path = directory / module.source.get('path', '')
                if path.exists():
                    module.path, module.commit = path, wanted
            continue"""
assert old in src
src = src.replace(old, new, 1)

# fetch(): skip when tarball marker present
old2 = """        if current and current == target and (not sparse or all((directory / path).exists() for path in paths)):
            _attach(members, directory, current, commits)
            continue"""
new2 = """        if current and current == target and (not sparse or all((directory / path).exists() for path in paths)):
            _attach(members, directory, current, commits)
            continue
        if unixnu_tarball_marker(directory, target).is_file() and all((directory / p).exists() for p in paths):
            _attach(members, directory, target, commits)
            continue"""
assert old2 in src
src = src.replace(old2, new2, 1)

old3 = """        else:
            git(directory, 'sparse-checkout', 'disable')
            run(['git', '-C', directory, 'fetch', '-q', '--depth', '1', 'origin', target])
        git(directory, 'checkout', '-q', '--detach', 'FETCH_HEAD')"""
new3 = """        else:
            git(directory, 'sparse-checkout', 'disable')
            try:
                run(['git', '-C', directory, 'fetch', '-q', '--depth', '1', 'origin', target])
            except Error:
                unixnu_tarball_populate(directory, entry, target)
                _attach(members, directory, target, commits)
                continue
        git(directory, 'checkout', '-q', '--detach', 'FETCH_HEAD')"""
assert old3 in src
src = src.replace(old3, new3, 1)

io.open(p, 'w', encoding='utf-8').write(src)
print('patched')
PYEOF
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
