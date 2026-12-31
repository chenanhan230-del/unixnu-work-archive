#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== tree kits =="
ls "$T/kits" 2>/dev/null
echo "== hardcoded kit name in UniXNU scripts =="
grep -rln 'kits/gts7fewifi' /root/UniXNU/scripts | head
echo "== patch =="
grep -rl 'kits/gts7fewifi' /root/UniXNU/scripts | while read -r f; do
  sed -i 's#kits/gts7fewifi#kits/redwood#g' "$f" && echo "patched $f"
done
grep -rc 'kits/redwood' /root/UniXNU/scripts/build-platform-power.py /root/UniXNU/scripts/build-software-display.py /root/UniXNU/scripts/build-touch-input.py 2>/dev/null
