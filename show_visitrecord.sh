#!/bin/bash
F=/root/llvm-rel-src/llvm-project/clang/lib/AST/XnuTypeSignature.cpp
echo "== visitRecord =="
grep -n 'visitRecord\|class XnuGranuleComputer\|struct XnuGranuleComputer' "$F" | head -10
N=$(grep -n 'visitRecord' "$F" | head -1 | cut -d: -f1)
if [ -n "${N:-}" ]; then sed -n "$((N-2)),$((N+22))p" "$F"; fi
