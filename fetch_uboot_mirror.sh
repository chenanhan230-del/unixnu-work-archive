#!/bin/bash
# Probe U-Boot source mirrors for one that answers, then fetch the tarball from the first that works.
set -u
cd /tmp
MIRRORS=(
  "https://mirrors.dotsrc.org/u-boot/u-boot-2026.07.tar.bz2"
  "https://mirror.23m.com/u-boot/u-boot-2026.07.tar.bz2"
  "https://ftp.denx.de/pub/u-boot/u-boot-2026.07.tar.bz2"
  "https://codeload.github.com/u-boot/u-boot/tar.gz/refs/tags/v2026.07"
)
for url in "${MIRRORS[@]}"; do
    echo "== $url"
    code=$(curl -s -o /dev/null -w '%{http_code}' --connect-timeout 15 --max-time 30 -r 0-1023 "$url" 2>/dev/null)
    echo "   probe $code"
    if [ "$code" = "206" ] || [ "$code" = "200" ]; then
        case "$url" in
            *.tar.gz) out=/tmp/u-boot-src.tar.gz ;;
            *)        out=/tmp/u-boot-src.tar.bz2 ;;
        esac
        if curl -fL --retry 3 --connect-timeout 20 --max-time 900 -o "$out" "$url"; then
            echo "   fetched $out $(stat -c %s "$out") bytes"
            exit 0
        fi
    fi
done
echo "no mirror worked"
exit 1
