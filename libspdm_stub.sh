#!/bin/bash
set -eu
D=/root/UniXNU/out/feeds/mu_basecore-8f10084c/SecurityPkg/DeviceSecurity/SpdmLib/libspdm
mkdir -p "$D/include"
if [ -z "$(ls -A "$D/include" 2>/dev/null)" ]; then
  cat > "$D/include/libspdm_placeholder.h" <<'C'
/* Placeholder: the redwood firmware does not build the SPDM modules; this file only satisfies
 * SecurityPkg.dec's include-path check while the real libspdm submodule is unavailable. */
#ifndef LIBSPDM_PLACEHOLDER_H
#define LIBSPDM_PLACEHOLDER_H
#endif
C
  echo "libspdm placeholder include created"
fi
ls "$D/include"
