#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
sed -n '815,880p' "$T/scripts/build-xnu-4k-baseline.sh"
