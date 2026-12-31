#!/bin/bash
set -eu
W="/mnt/d/SteamLibrary/工作区/tmp/frames"
for n in 060 070 085 088; do
    ffmpeg -v error -y -i "/root/frames/f${n}.png" -vf 'transpose=1' "$W/r${n}.png"
done
ls "$W" | grep '^r'
