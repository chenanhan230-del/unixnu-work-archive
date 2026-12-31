#!/bin/bash
L=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel.log
n=$(wc -l < "$L")
start=$((n - 20))
[ "$start" -lt 1 ] && start=1
/root/krange.sh "$L" "$start" "$n" | cut -c1-200
