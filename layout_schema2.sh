#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== layout[...] keys used by scripts =="
grep -rhoE "layout\[['\"][a-zA-Z_]+['\"]\]" "$T/scripts" 2>/dev/null | sort | uniq -c | sort -rn | head -15
echo "== other layout consumers =="
grep -rhoE "(json\.loads\([a-z_]*layout[^)]*\)|plan\[['\"][a-zA-Z_]+['\"]\])" "$T/scripts" 2>/dev/null | head -10
echo "== does any script WRITE extents/segments layout? =="
grep -rln "extents" "$T/scripts" 2>/dev/null | head -8
