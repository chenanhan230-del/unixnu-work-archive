#!/bin/bash
L=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel.log
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$L" | tr -d '\r' | grep -o "No rule to make target '[^']*'" | sort -u | head -6
