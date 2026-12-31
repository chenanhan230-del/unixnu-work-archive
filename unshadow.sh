#!/bin/bash
D=/root/UniXNU-redwood/scripts
if [ -f "$D/build-arm-driver.py" ]; then
  mv "$D/build-arm-driver.py" "$D/build-arm-driver.py.t733-old" && echo "device copy renamed -> core UniXNU script wins"
fi
echo "== other device scripts shadowing core ones =="
for f in "$D"/*.py; do
  b=$(basename "$f")
  [ -f "/root/UniXNU/scripts/$b" ] && echo "shadowed: $b  (device $(stat -c %s "$f") vs core $(stat -c %s "/root/UniXNU/scripts/$b"))"
done
