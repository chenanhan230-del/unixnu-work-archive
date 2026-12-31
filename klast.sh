#!/bin/bash
f="${1:-/tmp/k1.log}"; n="${2:-120}"
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' "$f" | tr -d '\r' | tail -n "$n" | grep -nE '^\+ |^== |HTTP Error|prepare-|\.py|unixnu: ' | tail -n 40
