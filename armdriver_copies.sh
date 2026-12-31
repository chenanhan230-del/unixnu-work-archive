#!/bin/bash
echo "== copies of build-arm-driver.py =="
ls -l /root/UniXNU/scripts/build-arm-driver.py /root/UniXNU-redwood/scripts/build-arm-driver.py 2>/dev/null
echo "== component choices in each =="
grep -n 'SoftwareAES\|choices=' /root/UniXNU/scripts/build-arm-driver.py 2>/dev/null | head -5
grep -n 'SoftwareAES\|choices=' /root/UniXNU-redwood/scripts/build-arm-driver.py 2>/dev/null | head -5
echo "== which one the tree uses =="
grep -n 'SoftwareAES\|choices=' /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/scripts/build-arm-driver.py | head -5
