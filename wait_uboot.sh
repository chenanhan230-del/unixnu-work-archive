#!/bin/bash
# Wait for the U-Boot tarball to become complete, then report its size.
set -u
for i in $(seq 1 20); do
    size=$(stat -c %s /tmp/u-boot.tar.gz 2>/dev/null || echo 0)
    if tar tzf /tmp/u-boot.tar.gz >/dev/null 2>&1; then
        echo "complete: $size bytes"
        exit 0
    fi
    echo "size $size, waiting"
    sleep 15
done
echo "still incomplete"
