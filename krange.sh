#!/bin/bash
f="${1:-/tmp/k1.log}"; a="${2:-1}"; b="${3:-40}"
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$f" | tr -d '\r' | sed -n "${a},${b}p"
