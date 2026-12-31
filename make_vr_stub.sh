#!/bin/bash
set -eu
D=/root/UniXNU-redwood
K="$D/kits/VerifiedRoot"
mkdir -p "$K/include" "$K/stub"

cat > "$K/include/VerifiedBlockPolicy.h" <<'EOF'
/* Bring-up stand-in for the generated verified-root policy table.
 * The real table is emitted by scripts/build-root-policy-archive.py from Apple-signed
 * manifests; without those the tree publishes no policy, so nothing is authenticated. */
#ifndef VERIFIED_BLOCK_POLICY_H
#define VERIFIED_BLOCK_POLICY_H
#include <stdint.h>
#include "verified_root.h"
typedef struct {
    const uint8_t *manifest;
    uint64_t manifestBytes;
    const char *component;
} NativeVerifiedBlockPolicy;
extern const uint8_t verified_root_key[VR_KEY_BYTES];
extern const NativeVerifiedBlockPolicy verified_root_policies[];
extern const uint64_t verified_root_policy_count;
#endif
EOF

cat > "$K/stub/verified_root_stub.c" <<'EOF'
#include <stddef.h>
#include <stdint.h>
#include "verified_root.h"
#include "VerifiedBlockPolicy.h"

const uint8_t verified_root_key[VR_KEY_BYTES] = {0};
const uint64_t verified_root_policy_count = 0;
const NativeVerifiedBlockPolicy verified_root_policies[1] = {{0, 0, "none"}};

int vr_open(const uint8_t *envelope, size_t bytes, const uint8_t key[VR_KEY_BYTES],
            uint64_t generation, const struct vr_crypto *crypto, struct vr_view *view)
{
    (void)envelope; (void)bytes; (void)key; (void)generation; (void)crypto; (void)view;
    return VR_FORMAT;
}

int vr_open_header(const uint8_t *envelope, size_t bytes, const uint8_t key[VR_KEY_BYTES],
                   uint64_t generation, const struct vr_crypto *crypto, struct vr_view *view)
{
    (void)envelope; (void)bytes; (void)key; (void)generation; (void)crypto; (void)view;
    return VR_FORMAT;
}

int vr_verify_block(const struct vr_view *view, uint64_t block, const void *data, size_t bytes,
                    const struct vr_crypto *crypto)
{
    (void)view; (void)block; (void)data; (void)bytes; (void)crypto;
    return VR_FORMAT;
}

/* Referenced from the patched kernel; permissive during bring-up. */
int native_verified_block_root_authorized(void) { return 1; }
const void *native_verified_block_volume_device(void) { return 0; }
const uint8_t *native_verified_block_manifest_sha384(void) { return 0; }
EOF

cat > "$D/scripts/build-verified-root-stub.sh" <<'EOF'
#!/bin/bash
# Bring-up replacement for build-root-policy-archive.py: builds the empty verified-root policy archive.
set -eu
tree=${1:-.}
kit="$tree/kits/VerifiedRoot"
out="$tree/build/verified-root"
mkdir -p "$out"
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    -I "$kit/include" "$kit/stub/verified_root_stub.c" -o "$out/verified_root_stub.o"
rm -f "$out/libVerifiedRoot.a"
xcrun ar rcs "$out/libVerifiedRoot.a" "$out/verified_root_stub.o"
echo "$out/libVerifiedRoot.a"
EOF
chmod +x "$D/scripts/build-verified-root-stub.sh"

python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if 'build-verified-root-stub.sh' in t:
    print('archive entry already present')
else:
    marker = '  "build-native-ufs.sh",\n'
    assert marker in t
    t = t.replace(marker, marker + '  "build-verified-root-stub.sh",\n', 1)
    b.write_text(t)
    print('archive entry added')
PY
grep -n 'verified-root' "$D/board.toml" | head -3
