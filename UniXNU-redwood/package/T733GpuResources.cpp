// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSIterator.h>
#include <IOKit/IORegistryEntry.h>
#include <libkern/c++/OSData.h>
#include <string.h>
#include "NativeAdrenoA6xxService.h"
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>

extern "C" IOReturn armcpu_spi_register(uint32_t interrupt, bool edge,
    void (*callback)(void *), void *context);
extern "C" IOReturn armcpu_spi_enable(uint32_t interrupt);
extern "C" IOReturn armcpu_spi_disable(uint32_t interrupt);

static DTEntry t733_dt_gpu = NULL;
static DTEntry t733_dt_bus = NULL;

static const OSData *t733_dt_value(DTEntry entry, const char *name)
{
    if (!entry) { return NULL; }
    const void *value = NULL;
    unsigned int size = 0;
    if (SecureDTGetProperty(entry, name, &value, &size) != kSuccess || !value || !size) { return NULL; }
    return OSData::withBytes(value, size);
}

static const OSData *property(IORegistryEntry *entry, const char *name)
{
    const OSData *data = OSDynamicCast(OSData, entry->getProperty(name));
    if (data) { return data; }
    if (strcmp(name, "ranges") == 0) { return t733_dt_value(t733_dt_bus, name); }
    return t733_dt_value(t733_dt_gpu, name);
}

static bool scalar(IORegistryEntry *entry, const char *name, uint32_t &value)
{
    const OSData *data = property(entry, name);
    if (!data || data->getLength() != sizeof(value)) {
        return false;
    }

    memcpy(&value, data->getBytesNoCopy(), sizeof(value));
    return true;
}

static bool interrupt(IORegistryEntry *entry, const char *name, uint32_t &value)
{
    const OSData *specifiers = property(entry, "interrupts");
    const OSData *names = property(entry, "interrupt-names");
    if (!specifiers || specifiers->getLength() % 12 || !names) {
        return false;
    }

    const char *text = static_cast<const char *>(names->getBytesNoCopy());
    const size_t nameBytes = names->getLength();
    const uint8_t *bytes = static_cast<const uint8_t *>(specifiers->getBytesNoCopy());
    const size_t count = specifiers->getLength() / 12;
    size_t cursor = 0;
    for (size_t index = 0; index < count && cursor < nameBytes; ++index) {
        size_t length = strnlen(text + cursor, nameBytes - cursor);
        if (length == nameBytes - cursor) {
            return false;
        }

        if (strcmp(text + cursor, name) == 0) {
            uint32_t cells[3];
            memcpy(cells, bytes + index * 12, sizeof(cells));
            if (cells[0] != 0 || cells[1] > 987 || cells[2] != 4) {
                return false;
            }

            value = cells[1] + 32;
            return true;
        }

        cursor += length + 1;
    }

    return false;
}

extern "C" int native_adreno_a6xx_resources(NativeAdrenoA6xxResources *resources)
{
    if (!resources) {
        return -1;
    }

    IORegistryEntry *bus = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
    IORegistryEntry *gpu = nullptr;
    if (bus) {
        OSIterator *children = bus->getChildIterator(gIODTPlane);
        if (children) {
            OSObject *object = nullptr;
            while ((object = children->getNextObject())) {
                IORegistryEntry *child = OSDynamicCast(IORegistryEntry, object);
                if (!child) { continue; }
                if (child->getProperty("native-adreno-platform-reg")) {
                    IOLog("NativeAdrenoA6xx: dt candidate %s has adreno properties\n", child->getName());
                    if (!gpu) { gpu = child; }
                } else {
                    IOLog("NativeAdrenoA6xx: dt child %s no adreno props\n", child->getName());
                }
            }
            children->release();
        }
    }
    if (gpu) { gpu->retain(); } else { gpu = IORegistryEntry::fromPath("/arm-io/adreno", gIODTPlane); }
    if (!gpu || !bus) {
        if (gpu) {
            gpu->release();
        }
        if (bus) {
            bus->release();
        }
        return -1;
    }

    if (SecureDTLookupEntry(NULL, "/arm-io", &t733_dt_bus) != kSuccess) { t733_dt_bus = NULL; }
    if (SecureDTLookupEntry(NULL, "/arm-io/adreno", &t733_dt_gpu) != kSuccess) {
        t733_dt_gpu = NULL;
        if (SecureDTLookupEntry(NULL, "/arm-io/gpu@3d00000", &t733_dt_gpu) != kSuccess) { t733_dt_gpu = NULL; }
    }
    IOLog("NativeAdrenoA6xx: dtraw bus=%d gpu=%d chip=%d plat=%d names=%d\n",
        t733_dt_bus != NULL, t733_dt_gpu != NULL,
        t733_dt_value(t733_dt_gpu, "native-adreno-chip-id") != NULL,
        t733_dt_value(t733_dt_gpu, "native-adreno-platform-reg") != NULL,
        t733_dt_value(t733_dt_gpu, "native-adreno-reg-names") != NULL);

    NativeAdrenoA6xxResources result = {};
    const OSData *reg = property(gpu, "reg");
    const OSData *ranges = property(bus, "ranges");
    const OSData *platform = property(gpu, "native-adreno-platform-reg");
    const OSData *names = property(gpu, "native-adreno-reg-names");
    bool valid = reg && reg->getLength() == 16 && ranges && ranges->getLength() >= 24 &&
        platform && platform->getLength() % 16 == 0 && names;

    if (valid) {
        uint64_t gpuReg[2];
        uint64_t busRange[3];
        memcpy(gpuReg, reg->getBytesNoCopy(), sizeof(gpuReg));
        memcpy(busRange, ranges->getBytesNoCopy(), sizeof(busRange));
        valid = gpuReg[0] >= busRange[0] && gpuReg[1] &&
            gpuReg[0] - busRange[0] <= busRange[2] &&
            gpuReg[1] <= busRange[2] - (gpuReg[0] - busRange[0]);
        result.gpu = {busRange[1] + gpuReg[0] - busRange[0], gpuReg[1]};
    }

    struct NamedWindow {
        const char *name;
        NativeAdrenoA6xxWindow *window;
    };
    const NamedWindow windows[] = {
        {"gmu", &result.gmu}, {"smmu", &result.smmu},
        {"gpucc", &result.gpucc}, {"gcc", &result.gcc},
        {"pdc", &result.pdc}, {"rscc", &result.rscc},
        {"command-db", &result.commandDb}, {"rpmh", &result.rpmh},
        {"aop", &result.aop}, {"ipcc", &result.ipcc}, {"cx-misc", &result.cxMisc},
        {"zap", &result.zap},
        {"smmu-tcu", &result.smmuTcu},
        {"smmu-tbu-0", &result.smmuTbu[0]},
        {"smmu-tbu-1", &result.smmuTbu[1]},
        {"smmu-tbu-status-0", &result.smmuTbuStatus[0]},
        {"smmu-tbu-status-1", &result.smmuTbuStatus[1]},
    };

    if (valid) {
        const char *text = static_cast<const char *>(names->getBytesNoCopy());
        size_t cursor = 0;
        const size_t nameBytes = names->getLength();
        const size_t count = platform->getLength() / 16;
        const uint8_t *pairs = static_cast<const uint8_t *>(platform->getBytesNoCopy());
        for (size_t index = 0; index < count && valid; ++index) {
            if (cursor >= nameBytes) {
                valid = false;
                break;
            }

            size_t length = strnlen(text + cursor, nameBytes - cursor);
            if (length == nameBytes - cursor) {
                valid = false;
                break;
            }

            bool found = false;
            for (const NamedWindow &candidate : windows) {
                if (strcmp(candidate.name, text + cursor) == 0) {
                    if (candidate.window->bytes) {
                        valid = false;
                        break;
                    }

                    memcpy(candidate.window, pairs + index * 16, 16);
                    found = candidate.window->bytes &&
                        candidate.window->physical + candidate.window->bytes > candidate.window->physical;
                    break;
                }
            }
            valid = valid && found;
            cursor += length + 1;
        }
        valid = valid && cursor == nameBytes;
        for (const NamedWindow &candidate : windows) {
            valid = valid && candidate.window->bytes;
        }
    }

    struct NamedScalar {
        const char *name;
        uint32_t *value;
    };
    const NamedScalar scalars[] = {
        {"native-adreno-chip-id", &result.chipId},
        {"native-adreno-gmem-bytes", &result.gmemBytes},
        {"native-adreno-frequency-hz", &result.frequencyHz},
        {"native-adreno-ddr-type", &result.ddrType},
        {"native-adreno-highest-bank-bit", &result.highestBankBit},
        {"native-adreno-gpu-bank", &result.gpuBank},
        {"native-adreno-gpu-asid", &result.gpuAsid},
        {"native-adreno-gpu-slot", &result.gpuSlot},
        {"native-adreno-gpu-sid", &result.gpuSid},
        {"native-adreno-gpu-sid-mask", &result.gpuSidMask},
        {"native-adreno-gmu-bank", &result.gmuBank},
        {"native-adreno-gmu-asid", &result.gmuAsid},
        {"native-adreno-gmu-slot", &result.gmuSlot},
        {"native-adreno-gmu-sid", &result.gmuSid},
        {"native-adreno-gmu-sid-mask", &result.gmuSidMask},
        {"native-adreno-lpac-bank", &result.lpacBank},
        {"native-adreno-lpac-asid", &result.lpacAsid},
        {"native-adreno-lpac-slot", &result.lpacSlot},
        {"native-adreno-lpac-sid", &result.lpacSid},
        {"native-adreno-lpac-sid-mask", &result.lpacSidMask},
    };
    for (const NamedScalar &candidate : scalars) {
        valid = scalar(gpu, candidate.name, *candidate.value) && valid;
    }

    valid = interrupt(gpu, "smmu-global", result.smmuGlobalInterrupt) && valid;
    valid = interrupt(gpu, "gpu", result.gpuInterrupt) && valid;
    const char *contextInterruptNames[] = {
        "smmu-context-0", "smmu-context-1", "smmu-context-2", "smmu-context-3",
        "smmu-context-4", "smmu-context-5", "smmu-context-6", "smmu-context-7",
        "smmu-context-8", "smmu-context-9",
    };
    for (size_t bank = 0; bank < 10; ++bank) {
        valid = interrupt(gpu, contextInterruptNames[bank], result.smmuContextInterrupts[bank]) && valid;
    }

    // Yupik's two GPU TBUs own SID 0x000..0x3ff and 0x400..0x7ff.
    result.smmuTbuSidStart[0] = 0;
    result.smmuTbuSidStart[1] = 0x400;
    result.smmuTbuSidCount[0] = 0x400;
    result.smmuTbuSidCount[1] = 0x400;

    if (!valid) {
        IOLog("NativeAdrenoA6xx: dt invalid reg=%u ranges=%u plat=%u names=%u chip=%08x gmem=%08x freq=%u ddr=%u sid=%u/%u/%u asid=%u/%u/%u\n",
            reg ? reg->getLength() : 0u, ranges ? ranges->getLength() : 0u,
            platform ? platform->getLength() : 0u, names ? names->getLength() : 0u,
            result.chipId, result.gmemBytes, result.frequencyHz, result.ddrType,
            result.gpuSid, result.gmuSid, result.lpacSid,
            result.gpuAsid, result.gmuAsid, result.lpacAsid);
    }
    gpu->release();
    bus->release();
    if (!valid) {
        return -1;
    }

    *resources = result;
    return 0;
}

extern "C" IOReturn native_adreno_smmu_register_irq(uint32_t interrupt,
    void (*callback)(void *), void *context)
{
    return armcpu_spi_register(interrupt, false, callback, context);
}

extern "C" IOReturn native_adreno_smmu_enable_irq(uint32_t interrupt)
{
    return armcpu_spi_enable(interrupt);
}

extern "C" IOReturn native_adreno_smmu_disable_irq(uint32_t interrupt)
{
    return armcpu_spi_disable(interrupt);
}
