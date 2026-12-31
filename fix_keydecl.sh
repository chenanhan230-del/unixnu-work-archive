#!/bin/bash
H=/root/UniXNU-redwood/kits/VerifiedRoot/include/VerifiedBlockPolicy.h
python3 - "$H" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
s = s.replace('extern const uint8_t verified_root_key[VR_KEY_BYTES];',
              'extern const uint8_t verified_root_key[];   /* NativeUfs.cpp declares it unsized too */')
io.open(p, 'w', encoding='utf-8').write(s)
print(open(p).read())
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
