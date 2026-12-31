#!/bin/bash
f="${1:-/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel-bootstrap.log}"
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$f" | tr -d '\r' | grep -nE 'command not found|No such file|not found|Error|error:|make.*\*\*\*' | tail -n "${2:-30}"
