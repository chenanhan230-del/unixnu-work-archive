#!/bin/bash
for f in /root/UniXNU/components.toml /root/UniXNU-redwood/components.toml /root/unixnu-sm7325-common/components.toml; do
  [ -f "$f" ] || continue
  n=$(grep -c 't733-inputs' "$f" 2>/dev/null || true)
  if [ "${n:-0}" -gt 0 ]; then
    sed -i 's#t733-inputs#redwood-inputs#g' "$f"
    echo "$f: $n replaced"
  fi
done
grep -rn 'redwood-inputs' /root/UniXNU/components.toml | head -3
grep -rn 't733-inputs' /root/UniXNU/components.toml /root/UniXNU-redwood/*.toml 2>/dev/null | head -3 || echo "no t733-inputs left in toml"
