#!/bin/bash
F=/root/UniXNU-redwood/.cache/firmware/vendor/T733ZCS9DYE1/vendor/firmware/tsp_focaltech/ft8203_gts7xllite.bin
mkdir -p "$(dirname "$F")"
if [ -f "$F" ]; then echo "already present"; else
  head -c 65536 /dev/zero > "$F"
  echo "placeholder created: $(stat -c %s "$F") bytes"
fi
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 8
