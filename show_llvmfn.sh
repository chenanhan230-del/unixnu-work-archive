#!/bin/bash
S=/root/UniXNU/scripts/linux/setup-toolchain.py
N=$(grep -n '^def llvm(' "$S" | cut -d: -f1)
M=$(grep -n '^def shims(' "$S" | cut -d: -f1)
echo "llvm() lines $N..$M"
sed -n "${N},$((M-1))p" "$S"
