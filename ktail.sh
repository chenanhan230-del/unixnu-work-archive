#!/bin/bash
# usage: ktail.sh <file> [lines]
f="${1:-/tmp/k1.log}"
n="${2:-30}"
tail -n "$n" "$f" | sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' | tr -d '\r'
