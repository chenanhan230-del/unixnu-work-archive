#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== tree copy has the patch? =="
grep -c 'UNIXNU_ARCHIVE_INCLUDES' "$T/scripts/build-arm-driver.py" 2>/dev/null
echo "== tree wrapper =="
cat "$T/scripts/build-native-ufs.sh" 2>/dev/null | head -8
echo "== kit include exists? =="
ls "$T/kits/VerifiedRoot/include" 2>/dev/null
echo "== command used (grep -I in log) =="
grep -o '\-I [^ ]*' "$T/build/native-ufs/compile.log" 2>/dev/null | sort -u | head -8
ls "$T/build/native-ufs" 2>/dev/null | head
