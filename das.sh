#!/bin/bash
# Disassemble a VA range of the built kernel.
export PATH=/usr/lib/llvm-18/bin:/usr/bin:/bin
K=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho
exec llvm-objdump -d --no-show-raw-insn "--start-address=$1" "--stop-address=$2" "$K"
