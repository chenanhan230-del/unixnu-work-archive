#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
REC="$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/startup.o.json"
ls -l "$REC" 2>/dev/null && rm -f "$REC" && echo "removed startup.o.json -> forces a bootstrap pass"
ls "$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/" 2>/dev/null | head -5
find "$T/build" -name 'link.filelist' 2>/dev/null | head -3
