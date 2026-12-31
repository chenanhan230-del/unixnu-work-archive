#!/bin/bash
set -eu
MU=/root/uefi-work/Mu-Silicium
D="$MU/Silicium-ACPI"
if [ -d "$D/lisa" ] || [ -f "$D/lisa/AcpiTables.inf" ]; then
  echo "Silicium-ACPI already present"
  exit 0
fi
mkdir -p "$D"
for ref in main master; do
  if curl -fL --retry 2 --connect-timeout 20 -o /tmp/acpi.tgz "https://codeload.github.com/Project-Silicium/Silicium-ACPI/tar.gz/$ref"; then
    tar xzf /tmp/acpi.tgz -C "$D" --strip-components=1
    echo "fetched Silicium-ACPI ($ref)"
    break
  fi
done
ls "$D" | head -5
