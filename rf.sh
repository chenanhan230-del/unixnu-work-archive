#!/bin/bash
# Resolve fault addresses against the built kernel's symbol table.
export PATH=/usr/lib/llvm-18/bin:/usr/bin:/bin
exec python3 /mnt/d/SteamLibrary/工作区/redwood-ios/tmp/resolve_fault.py "$@"
