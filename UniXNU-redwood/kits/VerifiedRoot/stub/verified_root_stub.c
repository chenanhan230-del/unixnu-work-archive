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
