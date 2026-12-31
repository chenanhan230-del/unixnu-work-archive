#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-software-display.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'archive_sha256' in s:
    print('already patched'); raise SystemExit(0)
old = """    (output / "build-report.json").write_text(json.dumps({
        "archive": str(archive), "kernelcache": str(args.kernelcache.resolve()),"""
new = """    import hashlib
    base = Path(str(tree)).resolve()
    report = {
        "archive": str(archive), "kernelcache": str(args.kernelcache.resolve()),"""
assert old in s, 'anchor missing'
s = s.replace(old, new, 1)
old2 = """        "hashes_recorded": False,
    }, indent=2) + "\\n")"""
new2 = """        "hashes_recorded": True,
    }
    # the kernel build verifies these two digests before it links this archive
    report["archive_sha256"] = hashlib.sha256(archive.read_bytes()).hexdigest()
    report["source_sha256"] = {
        str(Path(source).resolve().relative_to(base)): hashlib.sha256(Path(source).read_bytes()).hexdigest()
        for source in components
    }
    (output / "build-report.json").write_text(json.dumps(report, indent=2) + "\\n")"""
assert old2 in s, 'second anchor missing'
s = s.replace(old2, new2, 1)
io.open(p, 'w', encoding='utf-8').write(s)
print('patched: build report now carries archive_sha256 and source_sha256')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
