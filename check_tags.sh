#!/bin/bash
echo "--- grep UNIXNU_DRIVERKIT_TAG / TRUSTCACHE in UniXNU ---"
grep -rn "UNIXNU_DRIVERKIT_TAG\|UNIXNU_TRUSTCACHE_TAG\|UNIXNU_RECORD_HASHES" /root/UniXNU --include=*.py --include=*.toml --include=*.mk --include=Makefile* 2>/dev/null | head -20
echo "--- tree .cache/sources ls ---"
ls -la /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/sources | head -20
echo "--- xnu-work iokit ---"
ls -la /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/iokit 2>/dev/null | head -20
