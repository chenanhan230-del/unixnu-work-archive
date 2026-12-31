#!/bin/bash
L=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel-bootstrap.log
a="${1:-560}"; b="${2:-680}"
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$L" | tr -d '\r' | sed -n "${a},${b}p" | grep -vE '^\s*$' | head -80
