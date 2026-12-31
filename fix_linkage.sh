#!/bin/bash
H=/root/UniXNU-redwood/kits/VerifiedRoot/include/VerifiedBlockPolicy.h
cat > "$H" <<'EOF'
/* Bring-up stand-in for the generated verified-root policy table.
 * The real table is emitted by scripts/build-root-policy-archive.py from Apple-signed
 * manifests; without those the tree publishes no policy, so nothing is authenticated. */
#ifndef VERIFIED_BLOCK_POLICY_H
#define VERIFIED_BLOCK_POLICY_H
#include <stdint.h>
#include "verified_root.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    const uint8_t *manifest;
    uint64_t manifestBytes;
    const char *component;
} NativeVerifiedBlockPolicy;
extern const uint8_t verified_root_key[];
extern const NativeVerifiedBlockPolicy verified_root_policies[];
extern const uint64_t verified_root_policy_count;
#ifdef __cplusplus
}
#endif
#endif
EOF
echo "header rewritten with C linkage"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
