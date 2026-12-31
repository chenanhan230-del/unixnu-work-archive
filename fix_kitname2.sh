#!/bin/bash
echo "== hardcoded kit name in device repo scripts =="
grep -rln 'kits/gts7fewifi' /root/UniXNU-redwood/scripts /root/unixnu-sm7325-common 2>/dev/null | head
for f in $(grep -rl 'kits/gts7fewifi' /root/UniXNU-redwood/scripts 2>/dev/null); do
  sed -i 's#kits/gts7fewifi#kits/redwood#g' "$f" && echo "patched $f"
done
echo "== verify =="
grep -rn 'kits/redwood' /root/UniXNU-redwood/scripts/*.py 2>/dev/null | head -5
