#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== what the archive scripts read from <kit>-inputs =="
grep -rhoE '(t733|redwood)-inputs/[A-Za-z0-9._/-]+' "$T/scripts" 2>/dev/null | sort -u | head -20
echo "== IPSW output =="
ls -l /root/UniXNU/out/ipsw/21H461/ 2>/dev/null
echo "== kit name / firmware dir in device repo =="
grep -n 'kit\|inputs' /root/UniXNU-redwood/board.toml | head -10
ls -d /root/UniXNU-redwood/.cache/firmware/* 2>/dev/null | head
