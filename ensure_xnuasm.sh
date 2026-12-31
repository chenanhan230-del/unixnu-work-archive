#!/bin/bash
# corecrypto's arm64 asm picks its operand syntax from __apple_build_version__; our clang is not
# an Apple release toolchain, so force the V-register form that LLVM's assembler accepts.
H=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/arm64/corecrypto/arm64_isa_compatibility.h
[ -f "$H" ] || { echo "header not present yet: $H"; exit 0; }
if grep -q 'UNIXNU_V_CRYPTO' "$H"; then
  echo "already patched"
else
  python3 - "$H" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = "#if defined(__clang__) && ((defined(__apple_build_version__) && __apple_build_version__ > 5010000))"
new = "#if 1 /* UNIXNU_V_CRYPTO: LLVM's integrated assembler needs the v.4s operand form */"
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched arm64_isa_compatibility.h')
PY
fi
grep -n 'UNIXNU_V_CRYPTO' "$H"
