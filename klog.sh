#!/bin/bash
# show phase markers + all error lines from build log
f="${1:-/tmp/k1.log}"
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$f" | tr -d '\r' | grep -n -E '^(== |unixnu: )|error:|Error|fatal:|Traceback|HTTP Error' | tail -n "${2:-60}"
