#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-platform-power.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'UNIXNU_LOCAL_RELINK' in s:
    print('already patched'); raise SystemExit(0)
old = '''    run([
        "llvm-objcopy", "--remove-section=__DATA,__mod_init_func",
        "--globalize-symbol=__GLOBAL__sub_I_ShengPlatformPower.cpp", obj, late,
    ], output, "registration")'''
new = '''    # UNIXNU_LOCAL_RELINK: llvm-objcopy cannot drop a Mach-O section, so relink the object with cctools' ld64
    # and export the registration entry instead. The __mod_init_func entry stays, which only means the C++
    # constructor also runs at module load; the explicit call from the kernel stays valid.
    run([
        "xcrun", "ld", "-r", "-o", late, obj,
        "-exported_symbol", "_GLOBAL__sub_I_ShengPlatformPower.cpp",
    ], output, "registration")'''
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched build-platform-power.py')
PY
grep -n 'UNIXNU_LOCAL_RELINK' "$F" | head -2
