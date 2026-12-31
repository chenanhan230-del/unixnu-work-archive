#!/bin/bash
cat > /root/UniXNU-redwood/scripts/build-native-ufs.sh <<'EOF'
#!/bin/bash
# The pinned clang crashes on build-arm-driver.py's NativeUfs source, so this one archive is compiled with
# the distribution LLVM (the helper drops the Apple-only flags for that compiler).
export UNIXNU_ARCHIVE_CLANG=${UNIXNU_ARCHIVE_CLANG:-/usr/lib/llvm-18/bin/clang}
exec python3 "$(dirname "$0")/build-arm-driver.py" NativeUfs "$@"
EOF
chmod +x /root/UniXNU-redwood/scripts/build-native-ufs.sh
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
old = '  "env UNIXNU_ARCHIVE_CLANG=/usr/lib/llvm-18/bin/clang build-arm-driver.py NativeUfs",\n'
new = '  "build-native-ufs.sh",\n'
if old in t:
    b.write_text(t.replace(old, new, 1)); print('NativeUfs -> wrapper script')
else:
    print('unexpected entry')
PY
grep -n 'build-native-ufs' /root/UniXNU-redwood/board.toml
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 110
/root/ktail.sh /tmp/k1.log 8
