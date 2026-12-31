#!/bin/bash
K=/root/UniXNU-redwood/kits/VerifiedRoot
echo "== kit tree =="
find "$K" -maxdepth 2 -type f | head -20
echo "== sources compiled by the policy script =="
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
sed -n '96,120p' "$T/scripts/build-root-policy-archive.py"
