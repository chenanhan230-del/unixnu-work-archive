#!/bin/bash
# Turn this U-Boot into the vehicle for UniXNU: fastboot stays up, the host can run commands, and a memory
# block map can carry payload.img.
set -eu
cd /root/uefi-work/u-boot

for key in CONFIG_FASTBOOT_OEM_RUN CONFIG_BLKMAP CONFIG_CMD_BLKMAP CONFIG_CMD_FAT CONFIG_CMD_PART; do
    if grep -q "^${key}=" .config; then
        sed -i "s/^${key}=.*/${key}=y/" .config
    else
        printf '%s=y\n' "$key" >> .config
    fi
    echo "$key -> $(grep "^${key}=" .config | head -1)"
done

# boot straight into the fastboot gadget instead of autobooting the HakiOS loader
if grep -q '^CONFIG_BOOTCOMMAND=' .config; then
    sed -i 's|^CONFIG_BOOTCOMMAND=.*|CONFIG_BOOTCOMMAND="fastboot usb 0"|' .config
else
    printf 'CONFIG_BOOTCOMMAND="fastboot usb 0"\n' >> .config
fi
grep '^CONFIG_BOOTCOMMAND=' .config

make olddefconfig > /tmp/uboot-olddefconfig.log 2>&1
grep -E '^CONFIG_(FASTBOOT_OEM_RUN|BLKMAP|BOOTCOMMAND)' .config | head -5
