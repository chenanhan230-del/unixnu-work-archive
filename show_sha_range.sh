#!/bin/bash
S=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/arm64/corecrypto/sha256_compress_arm64.s
sed -n "${1:-300},${2:-400}p" "$S"
