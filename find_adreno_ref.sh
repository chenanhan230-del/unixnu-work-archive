#!/bin/bash
grep -rn 'adreno6xx' /root/UniXNU/scripts/unixnu/ 2>/dev/null | cut -c1-170 | head -8
echo "== also in xnu_env defaults? =="
grep -rn 'libAdreno6xx' /root/UniXNU/scripts /root/UniXNU-redwood 2>/dev/null | head -6
