#!/bin/bash
D=/root/UniXNU-redwood
echo "== device repo kits =="
ls "$D/kits" 2>/dev/null
echo "== ArmSmmu4K there? =="
find "$D/kits/ArmSmmu4K" -maxdepth 1 2>/dev/null | head -5
echo "== submodule status =="
git -C "$D" submodule status 2>&1 | head -12
echo "== .gitmodules kit entries =="
grep -A2 'kits/' "$D/.gitmodules" 2>/dev/null | head -20
