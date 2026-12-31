#!/bin/bash
set -eu
TREE=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
DRV_TAG=xnu-10063.121.3
TRUST_TAG=xnu-8796.101.5
WORK=/root/xnu-tags
mkdir -p "$WORK" "$WORK/a" "$WORK/b"

dl() {
  local tag="$1"
  if [ -s "$WORK/$tag.tar.gz" ]; then echo "have $tag"; return; fi
  for i in 1 2 3 4 5; do
    echo "download $tag (try $i)"
    if curl -fL --retry 2 --connect-timeout 20 -o "$WORK/$tag.tar.gz" \
        "https://codeload.github.com/apple-oss-distributions/xnu/tar.gz/$tag"; then return; fi
    sleep 5
  done
  echo "FAILED $tag"; exit 1
}

dl "$DRV_TAG"
dl "$TRUST_TAG"

tar -xzf "$WORK/$DRV_TAG.tar.gz" -C "$WORK/a" --wildcards "*/iokit/DriverKit/*" || true
tar -xzf "$WORK/$TRUST_TAG.tar.gz" -C "$WORK/b" --wildcards "*/EXTERNAL_HEADERS/TrustCache/*" || true

echo "--- driverkit tree ---"
find "$WORK/a" -name '*.h' | head -20
echo "count: $(find "$WORK/a" -name '*.h' | wc -l)"
echo "--- trustcache ---"
find "$WORK/b" -name '*.h' | head -10
echo "count: $(find "$WORK/b" -name '*.h' | wc -l)"
echo "TREE=$TREE"
ls -d "$TREE/.cache/sources" 2>/dev/null || echo "no .cache/sources yet"
