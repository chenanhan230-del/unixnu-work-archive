#!/bin/bash
# Rebuild the top-level XNU link.filelist from the per-component filelists the bootstrap pass left behind.
set -eu
O=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837
OUT="$O/link.filelist"
: > "$OUT"
count=0
while IFS= read -r list; do
    while IFS= read -r object; do
        [ -n "$object" ] || continue
        case "$object" in
            *SETUP*) continue ;;
        esac
        if [ -f "$object" ]; then
            printf '%s\n' "$object" >> "$OUT"
            count=$((count + 1))
        fi
    done < "$list"
done < <(find "$O" -name '*.filelist' ! -path '*/SETUP/*' | sort)
echo "objects in link.filelist: $count"
wc -l < "$OUT"
