#!/bin/bash
# Run the UniXNU kernel under XNULOADER (WSL paths) and grab the framebuffer while it is on screen.
set -u
REPO=/mnt/d/SteamLibrary/工作区/redwood-ios
cd "$REPO/01-hakios/hakios" || exit 1
export PATH="$PWD/tools/win-bin:$REPO/02-tools/bin:$REPO/02-tools/platform-tools:$PATH"
export TEMP="$REPO/02-tools/tmp"
export TMP="$TEMP"

echo "== state =="
./xl state 2>&1 | tail -1

if [ "$(./xl state 2>&1 | tail -1)" != "loader" ]; then
    echo "== enter loader =="
    FB_TIMEOUT=180 ./xl enter 2>&1 | tail -2
fi

echo "== run kernel in the background =="
( XL_RAMDISK=none FB_TIMEOUT=300 XL_SECS=40 ./xl run > /tmp/xlrun.log 2>&1 ) &
runpid=$!

for i in 1 2 3 4 5 6; do
    sleep 4
    ./xl screenshot "logs/unixnu-shot-$i.png" >/dev/null 2>&1 && echo "screenshot $i saved"
done

wait $runpid 2>/dev/null
echo "== run result =="
tail -4 /tmp/xlrun.log
ls -l logs/unixnu-shot-*.png 2>/dev/null | tail -3
