#!/bin/bash
export PATH=/usr/lib/llvm-18/bin:/usr/bin:/bin
export TMPDIR=/tmp
python3 /mnt/d/SteamLibrary/工作区/redwood-ios/tmp/callers.py "${1:?_current_percpu_base}"
