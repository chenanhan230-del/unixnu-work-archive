#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-software-display.py
grep -n 'build-report\|json.dumps\|report' "$F" | head -10
