// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSData.h>
#include <mach/kmod.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>

extern "C" kmod_info_t g_kernel_kmod_info;
extern "C" void displayStaticInit(void) __asm__("__GLOBAL__sub_I_NativeLegacyDisplay.cpp");
extern "C" IOService *native_legacy_display_allocate(void);
extern "C" void t733_keystore_start(void);
extern "C" IOReturn t733_dpu_capture_start(void);
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *);

static IOService *pendingDisplay;
static IOService *activeDisplay;
static IOPlatformDevice *activeProvider;
static bool initialized;
static bool consoleReleased;
static uint32_t completedFrames;
static uint32_t rejectedFrames;

static bool videoAvailable(PE_Video &video) {
    /* UNIXNU bring-up: one message covered five different failures, so nothing said *what* the
     * firmware reported. Print it before judging: a wrong geometry here decides whether the fix is
     * in the loader's mode or in this predicate. */
    int consoleError = PE_current_console(&video);
    IOLog("T733 display: console=%d base=%llx geometry=%ux%u depth=%u stride=%u rotate=%u display=%u\n",
        consoleError, (unsigned long long)video.v_baseAddr, (unsigned)video.v_width,
        (unsigned)video.v_height, (unsigned)video.v_depth, (unsigned)video.v_rowBytes,
        (unsigned)video.v_rotate, (unsigned)video.v_display);
    /* Follow the panel mode the bootloader reported (1080x2400 on redwood) instead of the
     * 1600x2560 of the SM-T733 tablet this port descends from. The provider's device memory is
     * built from these same fields, so this also satisfies NativeLegacyDisplay's
     * mapping->getLength() == rowBytes*height check. */
    return !consoleError && video.v_baseAddr &&
        video.v_width >= 320 && video.v_width <= 16384 &&
        video.v_height >= 320 && video.v_height <= 16384 &&
        video.v_depth == 32 && !video.v_rotate &&
        video.v_rowBytes >= video.v_width * 4 && video.v_rowBytes <= 65536;
}

static bool publishWord(IORegistryEntry *entry, const char *name, uint32_t value) {
    OSData *data = OSData::withBytes(&value, sizeof(value));
    bool result = data && entry->setProperty(name, data);
    OSSafeReleaseNULL(data);
    return result;
}

extern "C" void native_legacy_display_probe(void) {
    if (initialized) {
        return;
    }
    initialized = true;

    PE_Video video = {};
    if (!videoAvailable(video)) {
        IOLog("T733 display: firmware framebuffer geometry unavailable\n");
        return;
    }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        return;
    }
    displayStaticInit();
    OSReturn status = OSMetaClass::postModLoad(handle);
    if (status) {
        IOLog("T733 display: class registration failed %x\n", status);
        return;
    }

    IOService *display = native_legacy_display_allocate();
    if (!display || !display->init()) {
        OSSafeReleaseNULL(display);
        IOLog("T733 display: instance initialization failed\n");
        return;
    }
    pendingDisplay = display;
    IOLog("T733 display: initialized original Legacy, waiting for IOBSD\n");
}

static void native_legacy_display_late_probe_impl(void) {
    t733_keystore_start();
    IOService *display = pendingDisplay;
    if (!display) {
        return;
    }
    pendingDisplay = nullptr;

    kern_return_t load = OSKextLoadKextWithIdentifier("com.apple.iokit.IOSurface");
    OSDictionary *matching = IOService::nameMatching("IOCoreSurfaceRoot");
    IOService *surface = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    bool surfaceReady = load == KERN_SUCCESS && surface;
    OSSafeReleaseNULL(surface);
    OSSafeReleaseNULL(matching);
    PE_Video video = {};
    if (!surfaceReady || !videoAvailable(video)) {
        IOLog("T733 display: IOSurface unavailable status=%x\n", load);
        display->release();
        return;
    }

    IOService *parent = IOService::getResourceService();
    IORegistryEntry *treeParent = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
    IOPlatformDevice *provider = new IOPlatformDevice;
    IODeviceMemory *memory = IODeviceMemory::withRange(video.v_baseAddr, video.v_rowBytes * video.v_height);
    OSArray *ranges = OSArray::withCapacity(1);
    const char type[] = "display-subsystem";
    OSData *typeData = OSData::withBytes(type, sizeof(type));
    bool providerAttached = false, providerStarted = false, treeAttached = false;
    bool displayAttached = false, displayStarted = false;
    if (parent && treeParent && provider && memory && ranges && typeData && provider->init()) {
        ranges->setObject(memory);
        provider->setDeviceMemory(ranges);
        provider->setName("T733FirmwareFramebuffer");
        providerAttached = provider->attach(parent);
        if (providerAttached) {
            providerStarted = provider->start(parent);
        }
        if (providerStarted && provider->setProperty("device_type", typeData)) {
            provider->setName("gop-display", gIODTPlane);
            treeAttached = provider->attachToParent(treeParent, gIODTPlane);
        }
        SInt32 score = 0;
        if (treeAttached && display->probe(provider, &score) == display) {
            displayAttached = display->attach(provider);
        }
        if (displayAttached) {
            displayStarted = display->start(provider);
        }
    }

    OSSafeReleaseNULL(typeData);
    OSSafeReleaseNULL(ranges);
    OSSafeReleaseNULL(memory);
    if (displayStarted) {
        activeDisplay = display;
        activeProvider = provider;
        OSSafeReleaseNULL(treeParent);
        IOLog("T733 display: CPU framebuffer service ready %lux%lu stride=%lu\n",
            video.v_width, video.v_height, (unsigned long)video.v_rowBytes);
        /* The DPU register dump is 234 console lines printed exactly while the text console changes hands, and that
         * handover is where the console lock turns into a 3 s spin and every other CPU panics on it. Keep it for the
         * IOSurface scanout work (t733-dpu-scanout=1) instead of every boot. */
        unsigned captureEnabled = 0;
        if (PE_parse_boot_argn("t733-dpu-scanout", &captureEnabled, sizeof(captureEnabled)) && captureEnabled == 1) {
            t733_dpu_capture_start();
        }
        return;
    }

    IOLog("T733 display: start failed provider=%u tree=%u attached=%u\n",
          providerStarted, treeAttached, displayAttached);
    if (displayAttached) {
        display->detach(provider);
    }
    if (treeAttached) {
        provider->detachFromParent(treeParent, gIODTPlane);
    }
    if (providerStarted) {
        provider->stop(parent);
    }
    if (providerAttached) {
        provider->detach(parent);
    }
    OSSafeReleaseNULL(provider);
    OSSafeReleaseNULL(treeParent);
    display->release();
}

extern "C" void t733_touch_boot_ready(void);
extern "C" void native_legacy_display_late_probe(void) {
    native_legacy_display_late_probe_impl();
    // With USB diagnostics enabled, let its controller initialize before
    // the touch worker accesses shared GCC/TLMM resources.
    unsigned usbDebug = 0;
    PE_parse_boot_argn("native-usb-debug", &usbDebug, sizeof(usbDebug));
    if (usbDebug != 1) t733_touch_boot_ready();
}

/* t733 diag: render a coarse ASCII picture of the scanout buffer so the serial
 * console can report what the panel is actually showing. */
static IOMemoryMap *t733ScanoutMapping = nullptr;
extern "C" uintptr_t t733_scanout_va = 0;
extern "C" uint64_t t733_scanout_phys = 0;
static uint32_t t733ScanoutWidth = 0;
static uint32_t t733ScanoutHeight = 0;
static uint32_t t733ScanoutStride = 0;

extern "C" void t733_scanout_ascii_dump(unsigned cols, unsigned rows) {
    IOMemoryMap *mapping = t733ScanoutMapping;
    if (!mapping || !mapping->getVirtualAddress() || !t733ScanoutWidth || !t733ScanoutHeight || !t733ScanoutStride) {
        IOLog("T733 fbdump: no scanout mapping\n");
        return;
    }
    if (!cols || !rows || cols > 96 || rows > 48) {
        return;
    }
    const uint32_t *base = (const uint32_t *)mapping->getVirtualAddress();
    const char *ramp = " .:-=+*#%@";
    uint64_t nonBlack = 0;
    unsigned samples = 0;
    IOLog("T733 fbdump: begin %ux%u stride=%u\n", (unsigned)t733ScanoutWidth,
          (unsigned)t733ScanoutHeight, (unsigned)t733ScanoutStride);
    for (unsigned r = 0; r < rows; r++) {
        char line[128];
        unsigned n = 0;
        uint64_t y = (uint64_t)r * t733ScanoutHeight / rows;
        for (unsigned c = 0; c < cols; c++) {
            uint64_t x = (uint64_t)c * t733ScanoutWidth / cols;
            uint32_t pixel = base[y * t733ScanoutStride + x];
            unsigned lum = (((pixel >> 16) & 0xff) * 30 + ((pixel >> 8) & 0xff) * 59 +
                            (pixel & 0xff) * 11) / 100;
            if (pixel & 0x00ffffff) {
                nonBlack++;
            }
            samples++;
            line[n++] = ramp[lum * 9 / 255];
        }
        line[n] = 0;
        IOLog("T733 fbdump|%s|\n", line);
    }
    IOLog("T733 fbdump: end non-black=%llu/%u\n", (unsigned long long)nonBlack, samples);
}

extern "C" bool native_legacy_gop_mapping_observed(IOService *, IOMemoryMap *mapping,
                                                   uint32_t width, uint32_t height) {
    PE_Video video = {};
    if (!videoAvailable(video) || width != (uint32_t)video.v_width ||
        height != (uint32_t)video.v_height ||
        mapping->getPhysicalAddress() != video.v_baseAddr) {
        return false;
    }

    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!chosen) {
        return false;
    }
    bool result = publishWord(chosen, "display-scale", 2) && publishWord(chosen, "display-rotation", 0);
    chosen->release();
    t733ScanoutMapping = mapping;
    t733_scanout_va = mapping->getVirtualAddress();
    t733_scanout_phys = mapping->getPhysicalAddress();
    t733ScanoutWidth = (uint32_t)video.v_width;
    t733ScanoutHeight = (uint32_t)video.v_height;
    t733ScanoutStride = (uint32_t)(video.v_rowBytes / 4);
    IOLog("T733 display: scanout cache option=%llx physical=%llx bytes=%llu\n",
          (uint64_t)(mapping->getMapOptions() & kIOMapCacheMask),
          (uint64_t)mapping->getPhysicalAddress(), (uint64_t)mapping->getLength());
    return result;
}

/*
 * Whether the memory the driver mapped is the memory the panel scans is a fact only the
 * panel can answer: fill it and look.
 */
extern "C" void t733_scanout_paint(void)
{
    IOMemoryMap *mapping = t733ScanoutMapping;
    static unsigned paints;
    if (!mapping || !mapping->getVirtualAddress() || !t733ScanoutWidth || !t733ScanoutHeight || !t733ScanoutStride) {
        IOLog("T733 fbpaint: no scanout mapping\n");
        return;
    }
    static const uint32_t colours[5] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu, 0xff000000u};
    uint32_t colour = colours[paints % 5];
    ++paints;
    volatile uint32_t *pixels = (volatile uint32_t *)mapping->getVirtualAddress();
    for (uint64_t y = 0; y < t733ScanoutHeight; ++y) {
        volatile uint32_t *row = pixels + y * t733ScanoutStride;
        for (uint64_t x = 0; x < t733ScanoutStride; ++x) {
            row[x] = colour;
        }
    }
    IOLog("T733 fbpaint: filled %lux%lu stride=%lu colour=%08x phys=%llx\n",
        (unsigned long)t733ScanoutWidth, (unsigned long)t733ScanoutHeight,
        (unsigned long)t733ScanoutStride, colour,
        (unsigned long long)mapping->getPhysicalAddress());
}

extern "C" bool native_legacy_prepare_scanout(void) {
    if (!consoleReleased) {
        IOLog("T733 display: first CPU frame, releasing text console\n");
        PE_initialize_console(nullptr, kPEDisableScreen);
        consoleReleased = true;
    }
    return true;
}

extern "C" __attribute__((noreturn)) void native_legacy_backend_guard(unsigned slot, void *object, void *caller) {
    panic("T733 display: unsupported original backend slot=%u object=%p caller=%p frames=%u",
          slot, object, caller, completedFrames);
}

extern "C" void native_legacy_registration_observed(IOService *display) {
    IOLog("T733 display: registered %s\n", display->getMetaClass()->getClassName());
}

extern "C" void native_legacy_pm_observed(unsigned stage, IOReturn status, unsigned long ordinal) {
    IOLog("T733 display: PM stage=%u status=%x ordinal=%lu\n", stage, status, ordinal);
}

extern "C" void native_legacy_client_enter(task_t, uint32_t type) {
    IOLog("T733 display: opening user client type=%u\n", type);
}

extern "C" void native_legacy_client_observed(IOReturn status, IOUserClient *) {
    IOLog("T733 display: user client status=%x\n", status);
}

extern "C" void native_legacy_swap_validation_observed(bool accepted, unsigned reason, const void *, const void *) {
    if (!accepted && rejectedFrames++ < 16) {
        IOLog("T733 display: rejected swap reason=%u\n", reason);
    }
}

extern "C" void native_legacy_surface_rejected(uint64_t width, uint64_t height, uint32_t format,
                                               uint32_t planes, uint64_t stride, uint64_t allocation, uint64_t bytes) {
    if (rejectedFrames < 16) {
        IOLog("T733 display: surface %llux%llu format=%x planes=%u stride=%llu allocation=%llu bytes=%llu\n",
              width, height, format, planes, stride, allocation, bytes);
    }
}

extern "C" void native_legacy_transfer_observed(IOReturn status, const void *, uint64_t bytes) {
    if (status || completedFrames < 4) {
        IOLog("T733 display: CPU transfer status=%x bytes=%llu\n", status, bytes);
    }
}

extern "C" void native_legacy_retirement_observed(IOService *) {
    ++completedFrames;
    if (completedFrames <= 4) {
        IOLog("T733 display: completed frame=%u\n", completedFrames);
    }
}

extern "C" void native_legacy_copy_timing_observed(uint64_t ticks, uint64_t bytes) {
    if (completedFrames < 4) {
        IOLog("T733 display: CPU copy ticks=%llu bytes=%llu\n", ticks, bytes);
    }
}

extern "C" void t733_display_mapping_observed(uint64_t scanout, uint64_t surface) {
    static bool reported;
    if (reported) {
        return;
    }
    reported = true;

    // A fresh source read resolves any access-flag fault while interrupts are
    // still enabled, before AT inspects the current page-table entry.
    const volatile uint32_t *sourcePixel = reinterpret_cast<const volatile uint32_t *>(surface);
    const uint32_t pixel = *sourcePixel;
    (void)pixel;

    // Both mappings have been accessed by the first copy. The hardware
    // translation reports their effective attributes while they remain mapped.
    uint64_t savedPar, scanoutPar, surfacePar, mair, sctlr, mpidr;
    const boolean_t interruptsEnabled = ml_set_interrupts_enabled(FALSE);
    __asm__ volatile(
        "mrs %0, par_el1\n\t"
        "at s1e1r, %6\n\t"
        "isb\n\t"
        "mrs %1, par_el1\n\t"
        "at s1e1r, %7\n\t"
        "isb\n\t"
        "mrs %2, par_el1\n\t"
        "mrs %3, mair_el1\n\t"
        "mrs %4, sctlr_el1\n\t"
        "mrs %5, mpidr_el1\n\t"
        "msr par_el1, %0\n\t"
        : "=&r"(savedPar), "=&r"(scanoutPar), "=&r"(surfacePar),
          "=&r"(mair), "=&r"(sctlr), "=&r"(mpidr)
        : "r"(scanout), "r"(surface)
        : "memory");
    ml_set_interrupts_enabled(interruptsEnabled);

    IOLog("T733 display: mapping mpidr=%llx mair=%llx sctlr=%llx\n",
          mpidr, mair, sctlr);
    IOLog("T733 display: scanout va=%llx par=%llx attr=%02llx fault=%llu\n",
          scanout, scanoutPar, scanoutPar >> 56, scanoutPar & 1);
    IOLog("T733 display: surface va=%llx par=%llx attr=%02llx fault=%llu\n",
          surface, surfacePar, surfacePar >> 56, surfacePar & 1);
}

extern "C" void t733_display_submission_observed(uint64_t start, uint64_t mapTicks,
    uint64_t copyTicks, uint64_t totalTicks, uint64_t bytes,
    bool reused, uint64_t hits, uint64_t mappings, bool paired,
    uint64_t cpuStart, uint64_t cpuEnd, int boundCpu, uint64_t bindTicks) {
    static uint64_t frequency;
    static uint64_t previousStart;
    static uint64_t previousReport;
    static uint64_t submittedFrames;

    if (!frequency) {
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
        IOLog("T733 display: CPU timing frequency=%llu scans=0\n",
              frequency);
    }

    const uint64_t interval = previousStart ? start-previousStart : 0;
    previousStart = start;
    ++submittedFrames;

    if (submittedFrames <= 4 || start-previousReport >= frequency*30) {
        previousReport = start;
        IOLog("T733 display: CPU frame=%llu interval_ticks=%llu map_ticks=%llu "
              "copy_ticks=%llu total_ticks=%llu bytes=%llu source_reused=%u "
              "map_hits=%llu map_new=%llu paired=%u cpu_start=%llx cpu_end=%llx "
              "bound_cpu=%d bind_ticks=%llu\n",
              submittedFrames, interval, mapTicks, copyTicks, totalTicks, bytes,
              reused, hits, mappings, paired, cpuStart, cpuEnd, boundCpu, bindTicks);
    }
}

extern "C" void native_legacy_vsync_observed(unsigned event, unsigned hz) {
    if (event == 4 || event == 5) {
        IOLog("T733 display: refresh event=%u hz=%u\n", event, hz);
    }
}

extern "C" bool native_legacy_gpu_offer(void *, IOMemoryDescriptor *, uint64_t, uint32_t, uint32_t) {
    return false;
}

extern "C" void native_legacy_gpu_fallback_observed(int status) {
    IOLog("T733 display: CPU transfer selected status=%x\n", status);
}

extern "C" void native_legacy_swap_stage(unsigned) {
}

extern "C" void native_legacy_frame_observed(unsigned, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
}

extern "C" void native_legacy_frame_colors_observed(const uint32_t *, const uint64_t *, uint64_t) {
}
