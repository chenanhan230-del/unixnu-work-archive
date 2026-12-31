#!/bin/bash
SRC="/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios"
DST=/root/UniXNU-redwood/.cache/firmware/redwood-fw
mkdir -p "$DST"
for d in fw-audio fw-gpu fw-haptic fw-modem fw-wifi; do
  [ -d "$SRC/$d" ] || continue
  cp -a "$SRC/$d" "$DST/" && echo "copied $d"
done
echo "== inventory =="
for d in "$DST"/fw-*; do
  printf '%-28s %6s files %10s bytes\n' "$(basename "$d")" "$(find "$d" -type f | wc -l)" "$(du -sb "$d" | cut -f1)"
done
echo "== gpu firmware files =="
find "$DST/fw-gpu" -maxdepth 2 -type f 2>/dev/null | head -10
