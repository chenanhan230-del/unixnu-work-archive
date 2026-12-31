#!/bin/bash
L=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel.log
echo "== real errors =="
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$L" | tr -d '\r' | grep -nE 'error:|Error 1$|violat|not found' | grep -v 'Error 2' | tail -10
echo "== link command tail =="
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$L" | tr -d '\r' | tail -6
