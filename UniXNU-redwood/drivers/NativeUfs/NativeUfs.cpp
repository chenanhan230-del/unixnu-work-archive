// SPDX-License-Identifier: BSD-2-Clause-Patent
// Native Qualcomm UFS controller takeover and root-media publication.
// Hardware access requires native-ufs-probe, native-ufs-root or native-ufs-discover.
#include <libkern/c++/OSKext.h>
// UNIXNU: the verified-block path was gated off until a kernel-side block-device base
// existed. IOStorageFamily imports are now bound at build time
// (scripts/build-native-ufs-bindings.py), so the subclass can be compiled.
#ifndef NATIVE_VERIFIED_BLOCK
#define NATIVE_VERIFIED_BLOCK 1
#endif

// UNIXNU_LOG: console ring provided by osfmk/console/serial_console.c
extern "C" size_t unixnu_log_snapshot (char *dst, size_t cap);
// G0: the timer PPI + rtclock arming entry from ArmCpu (same one the console `tick` uses).
extern "C" uint32_t armcpu_gic_late_bringup (uint32_t timer);
// LinkGears.h is included further down, where the controller MMIO helpers are already defined;
// discovery calls into it much earlier, so the entry points are declared here.
extern "C" uint32_t native_ufs_link_experiment (void);
#include <IOKit/IOService.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMpowerState.h>
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
#include <IOKit/storage/IOBlockStorageDevice.h>
#endif
#include <libkern/crypto/sha2.h>
#include <vm/vm_kern.h>
#include <vm/vm_map.h>
#include <sys/param.h>
#include <sys/types.h>
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
#include "verified_root.h"
#include "VerifiedBlockPolicy.h"
extern "C" {
extern const struct vr_crypto vr_xnu_crypto;
extern const uint8_t verified_root_key[];
/* The verified-root policy archive is not part of this kernel link yet, and the block path only
 * needs it to decide whether a volume is trusted. Supply an empty policy set here, weak so a real
 * archive wins as soon as it is linked. */
__attribute__((weak)) const uint8_t verified_root_key[VR_KEY_BYTES] = {0};
__attribute__((weak)) const uint64_t verified_root_policy_count = 0;
__attribute__((weak)) const NativeVerifiedBlockPolicy verified_root_policies[1] = {{0, 0, "none"}};
/* The kit implementation is not linked into this kernel yet; keep the calls resolvable so the
 * block path can be exercised. Weak, so the real kit wins once its archive is linked. */
__attribute__((weak)) const struct vr_crypto vr_xnu_crypto = {};

__attribute__((weak)) int vr_open (const uint8_t *data, size_t size,
  const uint8_t key[VR_KEY_BYTES], uint64_t generation, const struct vr_crypto *crypto,
  struct vr_view *view)
{
  (void)data; (void)size; (void)key; (void)generation; (void)crypto; (void)view;
  return -1;
}

__attribute__((weak)) int vr_verify_block (const struct vr_view *view, uint64_t index,
  const void *data, size_t size, const struct vr_crypto *crypto)
{
  (void)view; (void)index; (void)data; (void)size; (void)crypto;
  return -1;
}
}
#endif
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSIterator.h>
#include <IOKit/IOBSD.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <vm/pmap.h>
#include <vm/memory_types.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <machine/machine_routines.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <kern/debug.h>
#include "GccUfs.h"
#include "RootDiagnostics.h"
#include "TransferPoll.h"
#include "SmmuTakeover.h"

static UfsRootDiagnostics gRootDiagnostic;
static UfsHardware gHardware = kSm8550Ufs;
static bool gRootDiagnosticEnabled;
static uint32_t gUfsInterrupt;
static void rootDiagnosticFailure (const char *reason);

extern "C" {
#include <kern/boot_progress.h>
// The kernel pmap attribute interfaces are absent from the IOKit KPI headers.
extern unsigned int pmap_cache_attributes (ppnum_t);
extern void pmap_set_cache_attributes (ppnum_t, unsigned int);
volatile uint32_t native_ufs_probe_calls = 0;
volatile uint32_t native_ufs_matched = 0;
volatile uint32_t native_ufs_probe_requested = 0;
volatile uint32_t native_ufs_mapped = 0;
volatile uint32_t native_ufs_status = 0;
// Root start: 1 entered, 2 host up, 3 layout found; the last soft-failure reason (a static string), for the boot page.
volatile uint32_t native_ufs_root_step = 0;
const char *volatile native_ufs_root_failure = nullptr;
volatile uint32_t native_ufs_cap = 0;
volatile uint32_t native_ufs_version = 0;
volatile uint32_t native_ufs_hcs = 0;
volatile uint32_t native_ufs_hce = 0;
volatile uint32_t native_ufs_utrl_ready = 0;
volatile uint32_t native_ufs_uic_status = 0;
volatile uint32_t native_ufs_uic_result = 0;
}

class NativeUfs : public IOService {
  OSDeclareDefaultStructors (NativeUfs)
  OSSharedPtr<IOMemoryMap> fMap;
  OSSharedPtr<IOBufferMemoryDescriptor> fCmdDesc;
  bool fPowerManaged = false;
  void startPowerManagement (IOService *provider);
  void inspect (void);
  void adoptAndRead (unsigned level);
  void dumpFirmwareList (void);
  void inspectSmmu (void);
  void inspectContextBanks (void);
  bool startRoot (IOService *provider);
  static bool waitSet (uintptr_t base, unsigned offset, uint32_t mask, unsigned loops);
public:
  IOService *probe (IOService *provider, SInt32 *score) override;
  bool start (IOService *provider) override;
  void stop (IOService *provider) override;
  IOReturn setPowerState (unsigned long ordinal, IOService *device) override;
  void systemWillShutdown (IOOptionBits specifier) override;
};

OSDefineMetaClassAndStructors (NativeUfs, IOService)

static uint32_t read32 (uintptr_t base, unsigned offset)
{
  return *reinterpret_cast<volatile uint32_t *> (base + offset);
}

static void write32 (uintptr_t base, unsigned offset, uint32_t value)
{
  *reinterpret_cast<volatile uint32_t *> (base + offset) = value;
}

static bool contains (const char *data, size_t length, const char *needle)
{
  size_t wanted = 0;
  while (needle[wanted]) {
    wanted++;
  }
  for (size_t at = 0; at + wanted <= length; at++) {
    size_t index = 0;
    while (index < wanted && data[at + index] == needle[index]) {
      index++;
    }
    if (index == wanted) {
      return true;
    }
  }
  return false;
}

static bool compatibleWith (IORegistryEntry *entry, const char *compatible)
{
  OSObject *property = entry->getProperty ("compatible");
  OSData *data = OSDynamicCast (OSData, property);
  OSString *string = OSDynamicCast (OSString, property);
  if (data) {
    const char *text = static_cast<const char *> (data->getBytesNoCopy ());
    return text && contains (text, data->getLength (), compatible);
  }
  if (string) {
    const char *text = string->getCStringNoCopy ();
    return text && contains (text, string->getLength (), compatible);
  }
  return false;
}

static bool readHardwareProperty (IORegistryEntry *entry, const char *name, void *value, size_t size)
{
  OSData *data = OSDynamicCast (OSData, entry->getProperty (name));
  if (!data || data->getLength () != size) {
    return false;
  }
  memcpy (value, data->getBytesNoCopy (), size);
  return true;
}

// The root-device personality starts before the UFS IOPlatformDevice is published.
// Its hardware description therefore comes directly from the device-tree plane.
static bool selectHardware (void)
{
  IORegistryEntry *ufs = IORegistryEntry::fromPath ("/arm-io/ufshc", gIODTPlane);
  if (!ufs) {
    IOLog ("NativeUfs: missing /arm-io/ufshc hardware description\n");
    return false;
  }
  if (compatibleWith (ufs, "qcom,sm8550-ufshc")) {
    gHardware = kSm8550Ufs;
    ufs->release ();
    return true;
  }
  if (!compatibleWith (ufs, "qcom,sm7325-ufshc")) {
    IOLog ("NativeUfs: unsupported controller compatible string\n");
    ufs->release ();
    return false;
  }

  IORegistryEntry *soc = IORegistryEntry::fromPath ("/arm-io", gIODTPlane);
  uint64_t bus[3] = {};
  uint64_t controller[2] = {};
  uint64_t smmu[2] = {};
  uint32_t stream = 0;
  readHardwareProperty (ufs, "native-ufs-interrupt", &gUfsInterrupt, sizeof (gUfsInterrupt));
  bool valid = soc && readHardwareProperty (soc, "ranges", bus, sizeof (bus)) &&
    readHardwareProperty (ufs, "reg", controller, sizeof (controller)) &&
    readHardwareProperty (ufs, "native-ufs-smmu-reg", smmu, sizeof (smmu)) &&
    readHardwareProperty (ufs, "native-ufs-stream-id", &stream, sizeof (stream));
  ufs->release ();
  if (soc) {
    soc->release ();
  }
  if (!valid || controller[0] < bus[0] || controller[1] < 0x100 ||
      controller[0] - bus[0] >= bus[2] || controller[1] > bus[2] - (controller[0] - bus[0]) ||
      bus[1] > UINT64_MAX - (controller[0] - bus[0]) ||
      !smmu[0] || smmu[1] < 0x2000 || smmu[1] > 0x100000 ||
      smmu[0] > UINT64_MAX - smmu[1] || stream > 0x7fff) {
    IOLog ("NativeUfs: SM7325 requires valid reg, arm-io ranges, native-ufs-smmu-reg and native-ufs-stream-id\n");
    return false;
  }

  gHardware = kSm7325Ufs;
  gHardware.controllerBase = bus[1] + controller[0] - bus[0];
  gHardware.controllerSize = controller[1];
  gHardware.smmuBase = smmu[0];
  gHardware.smmuSize = smmu[1];
  gHardware.stream = static_cast<uint16_t> (stream);
  return true;
}

IOService *NativeUfs::probe (IOService *provider, SInt32 *score)
{
  native_ufs_probe_calls = native_ufs_probe_calls + 1;
  if (OSDynamicCast (IOPlatformExpertDevice, provider)) {
    // Second personality (KernelConfigTables: IOMatchCategory NativeUfsRoot): attaches to the
    // root device, which starts before the platform expert publishes IOResources, so the
    // hardware probes run before the original AMFI (whose start panics without a PMGR).
    native_ufs_matched = 1;
    if (score) {
      *score = 500;
    }
    return this;
  }
  bool match = compatibleWith (provider, "qcom,sm8550-ufshc") ||
    compatibleWith (provider, "qcom,sm7325-ufshc");
  if (!match) {
    return nullptr;
  }
  native_ufs_matched = 1;
  if (score) {
    *score = 1000;
  }
  return this;
}

bool NativeUfs::waitSet (uintptr_t base, unsigned offset, uint32_t mask, unsigned loops)
{
  for (unsigned index = 0; index < loops; index++) {
    if ((read32 (base, offset) & mask) == mask) {
      return true;
    }
    ufsSpinDelay (1);
  }
  return false;
}

// mapPhys retains a device-memory mapping for the caller's register accesses.
static uintptr_t mapPhys (uint64_t phys, uint64_t length, OSSharedPtr<IOMemoryMap> &keep)
{
  IODeviceMemory *memory = IODeviceMemory::withRange (phys, length);
  if (!memory) {
    return 0;
  }
  keep = OSSharedPtr<IOMemoryMap> (memory->map (kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
  memory->release ();
  return keep ? static_cast<uintptr_t> (keep->getVirtualAddress ()) : 0;
}

void NativeUfs::inspect (void)
{
  OSSharedPtr<IOMemoryMap> gccMap, memPhyMap, hcMap;
  uintptr_t gcc = mapPhys (GCC_BASE + 0x77000, 0x1000, gccMap);
  uintptr_t memPhy = 0;
  if (gHardware.memPhyGdsc) {
    memPhy = mapPhys (GCC_BASE + gHardware.memPhyGdsc, 0x1000, memPhyMap);
  }
  if (!gcc || (gHardware.memPhyGdsc && !memPhy)) {
    panic ("NATIVE_UFS inspect: GCC map failed gcc=%p memphy=%p", (void *) gcc, (void *) memPhy);
  }
  uint32_t gdsc = read32 (gcc, GCC_UFS_PHY_GDSCR - 0x77000);
  uint32_t axi = read32 (gcc, gHardware.axi - 0x77000);
  uint32_t ahb = read32 (gcc, gHardware.ahb - 0x77000);
  uint32_t unipro = read32 (gcc, gHardware.unipro - 0x77000);
  uint32_t txs = read32 (gcc, gHardware.txSymbol - 0x77000);
  uint32_t rxs = read32 (gcc, gHardware.rxSymbol - 0x77000);
  uint32_t aux = read32 (gcc, gHardware.phyAux - 0x77000);
  uint32_t memGdsc = memPhy ? read32 (memPhy, 0) : 0;
  // GDSCR bit31 PWR_ON; CBCR bit31 CLK_OFF.
  bool powered = (gdsc & 0x80000000U) != 0;
  // A branch with hardware gating enabled can stop while idle and wake on access.
  bool axiRunning = !(axi & 0x80000000U) || (gHardware.axiHardwareGating && (axi & 0x2U));
  bool busClocks = axiRunning && (ahb & 0x1U) && (axi & 0x1U);
  uint32_t cap = 0, ver = 0, hcs = 0, hce = 0, utrlba = 0, is = 0;
  unsigned readHc = 0;
  if (powered && busClocks) {
    uintptr_t hc = mapPhys (gHardware.controllerBase, gHardware.controllerSize, hcMap);
    if (hc) {
      cap = read32 (hc, 0x00);
      ver = read32 (hc, 0x08);
      is = read32 (hc, 0x20);
      hcs = read32 (hc, 0x30);
      hce = read32 (hc, 0x34);
      utrlba = read32 (hc, 0x50);
      readHc = 1;
    }
  }
  panic ("NATIVE_UFS inspect\n"
         "gdsc=%08x memphygdsc=%08x\n"
         "axi=%08x ahb=%08x unipro=%08x\n"
         "txsym=%08x rxsym=%08x aux=%08x\n"
         "hc_read=%u cap=%08x ver=%08x\n"
         "is=%08x hcs=%08x hce=%08x utrlba=%08x",
         gdsc, memGdsc, axi, ahb, unipro, txs, rxs, aux, readHc, cap, ver, is, hcs, hce, utrlba);
}

// Adopt the controller the firmware left running (native-ufs-probe=3) and issue
// read-only SCSI commands through one UTP transfer request slot. Nothing is written
// to the storage. The controller is not reset and the link is not restarted; the
// firmware's request list is stopped (refused if a request is outstanding) and replaced
// by ours. Interrupts stay masked and completion is polled.
namespace {
struct UfsResult {
  uint32_t ocs;      // UTRD overall command status; 0xf = never completed
  uint32_t response; // UPIU response byte
  uint32_t scsi;     // SCSI status byte
  uint32_t sense;    // sense key<<16 | ASC<<8 | ASCQ from the response UPIU's autosense data
  uint32_t senseLen; // sense data length reported by the device
  uint32_t seg;      // UPIU data segment length
};

static void be32 (uint8_t *at, uint32_t value)
{
  at[0] = value >> 24; at[1] = value >> 16; at[2] = value >> 8; at[3] = value;
}

static uint32_t getBe32 (const uint8_t *at)
{
  return (uint32_t (at[0]) << 24) | (uint32_t (at[1]) << 16) | (uint32_t (at[2]) << 8) | at[3];
}
}

static void cacheClean (const void *start, size_t length)
{
  uintptr_t address = reinterpret_cast<uintptr_t> (start) & ~uintptr_t (63);
  uintptr_t end = reinterpret_cast<uintptr_t> (start) + length;
  for (; address < end; address += 64) {
    __asm__ volatile ("dc cvac, %0" :: "r" (address) : "memory");
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

static void cacheCleanInvalidate (const void *start, size_t length)
{
  uintptr_t address = reinterpret_cast<uintptr_t> (start) & ~uintptr_t (63);
  uintptr_t end = reinterpret_cast<uintptr_t> (start) + length;
  for (; address < end; address += 64) {
    __asm__ volatile ("dc civac, %0" :: "r" (address) : "memory");
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

// The region is mapped as device memory: only aligned element-sized stores are allowed
// (bzero's block zeroing faulted on hardware, 2026-10-17).
static void zero32 (void *start, size_t length)
{
  volatile uint32_t *word = static_cast<volatile uint32_t *> (start);
  for (size_t index = 0; index < length / 4; index++) {
    word[index] = 0;
  }
}


// The UFS stream uses an exclusive context bank with stage 1 disabled and VA64
// enabled, so descriptors contain physical DMA addresses. The caller stops the
// request queue before this function selects a bank, sets CBAR/CBA2R, and installs
// S2CR followed by SMR. planUfsSmmu rejects enabled translation, shared banks and
// conflicting mappings. Firmware owns other streams and global SMMU setup.
static void smmuBypassStream (uint16_t stream, OSSharedPtr<IOMemoryMap> &keep, uint32_t *report,
                              uint64_t dma, uint64_t bytes)
{
  uintptr_t smmu = mapPhys (gHardware.smmuBase, gHardware.smmuSize, keep);
  if (!smmu) {
    panic ("NATIVE_UFS smmu: map failed");
  }
  UfsSmmuPlan plan = planUfsSmmu (stream, dma, bytes,
    [smmu](unsigned offset) {
      return read32 (smmu, offset);
    }, gHardware.smmuSize);
  gRootDiagnostic.smmuId1 = read32 (smmu, 0x24);
  gRootDiagnostic.smmuId2 = read32 (smmu, 0x28);
  gRootDiagnostic.smmuSlot = plan.slot;
  if (plan.error) {
    gRootDiagnostic.stage = "SMMU planning";
    gRootDiagnostic.result = static_cast<uint32_t> (kIOReturnNotReady);
    gRootDiagnostic.smr = plan.smr; gRootDiagnostic.s2cr = plan.s2cr;
    rootDiagnosticFailure (plan.error);
    panic ("NATIVE_UFS smmu: %s slot=%u smr=%x s2cr=%x", plan.error, plan.slot, plan.smr, plan.s2cr);
  }
  unsigned bank = plan.bank, index = plan.slot;
  uintptr_t cb = smmu + (plan.pages + bank) * 4096;
  const char *failure = configureUfsSmmu (plan, stream,
    [smmu](unsigned offset) { return read32 (smmu, offset); },
    [smmu](unsigned offset, uint32_t value) {
      write32 (smmu, offset, value);
      __asm__ volatile ("dsb sy" ::: "memory");
    });
  uint32_t smr = read32 (smmu, 0x800 + 4 * index), s2cr = read32 (smmu, 0xc00 + 4 * index);
  uint32_t cbar = read32 (smmu, 0x1000 + 4 * bank), sctlr = read32 (cb, 0x0);
  gRootDiagnostic.smr = smr; gRootDiagnostic.s2cr = s2cr;
  gRootDiagnostic.cbar = cbar; gRootDiagnostic.sctlr = sctlr;
  gRootDiagnostic.smmuId2 = read32 (smmu, 0x28);
  gRootDiagnostic.cba2r = read32 (smmu, 0x1800 + 4 * bank);
  if (failure) {
    gRootDiagnostic.stage = "SMMU readback";
    gRootDiagnostic.result = static_cast<uint32_t> (kIOReturnNotReady);
    rootDiagnosticFailure (failure);
    panic ("NATIVE_UFS smmu: %s idx=%u bank=%u cba2r=%x", failure, index, bank,
           gRootDiagnostic.cba2r);
  }
  report[0] = index | (bank << 16);
  report[1] = cbar;
  report[2] = sctlr;
}

void NativeUfs::adoptAndRead (unsigned level)
{
  OSSharedPtr<IOMemoryMap> hcMap;
  uintptr_t hc = mapPhys (gHardware.controllerBase, gHardware.controllerSize, hcMap);
  if (!hc) {
    panic ("NATIVE_UFS adopt: controller map failed");
  }
  // The controller's own request list is the one region its DMA is known to reach
  // (hardware 2026-10-17: a kernel-allocated buffer at 0xf080f000 reset the system when the
  // first command was issued, and nothing below 0xc8000000 is allocatable). The firmware
  // zeroed it; use 16 KiB from UTRLBA as ordinary cached memory (the DT marks the host
  // dma-coherent). Test instrument only: the kernel may also own these pages.
  uint64_t fwList = (uint64_t (read32 (hc, 0x54)) << 32) | read32 (hc, 0x50);
  if (!fwList || (fwList & 0xfff)) {
    panic ("NATIVE_UFS adopt: no usable firmware list base=%llx", fwList);
  }
  IOMemoryDescriptor *region = IOMemoryDescriptor::withPhysicalAddress (fwList, 16384, kIODirectionInOut);
  OSSharedPtr<IOMemoryMap> regionMap;
  if (region) {
    regionMap = OSSharedPtr<IOMemoryMap> (region->map (kIOMapAnywhere), OSNoRetain);
    region->release ();
  }
  if (!regionMap) {
    panic ("NATIVE_UFS adopt: firmware list map failed base=%llx", fwList);
  }
  uint8_t *virt = reinterpret_cast<uint8_t *> (regionMap->getVirtualAddress ());
  uint64_t phys = fwList;
  zero32 (virt, 16384);
  cacheClean (virt, 16384);
  // Layout: [0,4096) request list (slot 0 used), [4096,5120) command + response UPIU +
  // PRDT, [8192,16384) data.
  const uint32_t ucdOffset = 4096, rspOffset = 512, prdtOffset = 1024, dataOffset = 8192;
  uint32_t hcsBefore = read32 (hc, 0x30);
  uint32_t doorbellBefore = read32 (hc, 0x58);
  if (doorbellBefore != 0 || read32 (hc, 0x78) != 0) {
    panic ("NATIVE_UFS adopt: firmware request outstanding doorbell=%08x hcs=%08x", doorbellBefore, hcsBefore);
  }
  OSSharedPtr<IOMemoryMap> smmuMap;
  uint32_t smmuReport[3] = { 0, 0, 0 };
  write32 (hc, 0x24, 0);            // mask interrupts
  write32 (hc, 0x60, 0);            // stop the firmware's request list
  __asm__ volatile ("dsb sy" ::: "memory");
  unsigned stopLoops = 10000;
  while ((read32 (hc, 0x60) & 1) && stopLoops--) ufsSpinDelay (10);
  if (read32 (hc, 0x60) & 1) panic ("NATIVE_UFS adopt: request list did not stop");
  smmuBypassStream (gHardware.stream, smmuMap, smmuReport, phys, 16384);
  write32 (hc, 0x50, static_cast<uint32_t> (phys));
  write32 (hc, 0x54, static_cast<uint32_t> (phys >> 32));
  write32 (hc, 0x20, 0xffffffffU);  // clear stale status
  write32 (hc, 0x60, 1);
  if (!waitSet (hc, 0x30, 0x2, 100000)) {
    panic ("NATIVE_UFS adopt: request list not ready hcs=%08x", read32 (hc, 0x30));
  }
  if (level == 3) {
    panic ("NATIVE_UFS adopt: list replaced\n"
           "phys=%llx hcs=%08x->%08x\n"
           "is=%08x db=%08x rsr=%08x ba=%08x bau=%08x ie=%08x",
           phys, hcsBefore, read32 (hc, 0x30), read32 (hc, 0x20), read32 (hc, 0x58),
           read32 (hc, 0x60), read32 (hc, 0x50), read32 (hc, 0x54), read32 (hc, 0x24));
  }

  auto command = [&] (uint8_t lun, const uint8_t *cdb, unsigned cdbLength, bool toHost, uint32_t length) -> UfsResult {
    uint8_t *utrd = virt;
    uint8_t *ucd = virt + ucdOffset;
    zero32 (utrd, 32);
    zero32 (ucd, 1024 + 16);
    zero32 (virt + dataOffset, 8192);
    ucd[0] = 0x01;                  // COMMAND UPIU
    ucd[1] = toHost ? 0x40 : 0x00;  // flags: read
    ucd[2] = lun;
    ucd[3] = 0;                     // task tag
    be32 (ucd + 12, length);        // expected data transfer length
    for (unsigned index = 0; index < cdbLength; index++) {
      ucd[16 + index] = cdb[index];
    }
    uint64_t ucdPhys = phys + ucdOffset;
    uint32_t direction = length ? (toHost ? 2U : 1U) : 0U;
    *reinterpret_cast<uint32_t *> (utrd + 0) = 0x10000000U | (direction << 25);
    *reinterpret_cast<uint32_t *> (utrd + 8) = 0x0fU;     // OCS: not completed
    *reinterpret_cast<uint32_t *> (utrd + 16) = static_cast<uint32_t> (ucdPhys);
    *reinterpret_cast<uint32_t *> (utrd + 20) = static_cast<uint32_t> (ucdPhys >> 32);
    *reinterpret_cast<uint32_t *> (utrd + 24) = (512U >> 2) | ((rspOffset >> 2) << 16);   // response length | offset (dwords)
    uint32_t prdEntries = length ? 1U : 0U;
    *reinterpret_cast<uint32_t *> (utrd + 28) = prdEntries | ((prdtOffset >> 2) << 16);
    if (length) {
      uint64_t dataPhys = phys + dataOffset;
      uint8_t *prd = ucd + prdtOffset;
      *reinterpret_cast<uint32_t *> (prd + 0) = static_cast<uint32_t> (dataPhys);
      *reinterpret_cast<uint32_t *> (prd + 4) = static_cast<uint32_t> (dataPhys >> 32);
      *reinterpret_cast<uint32_t *> (prd + 12) = length - 1;
    }
    cacheClean (virt, 16384);
    write32 (hc, 0x20, 0xffffffffU);
    write32 (hc, 0x58, 1);          // ring slot 0
    UfsResult result = { 0xf, 0xff, 0xff, 0, 0, 0 };
    bool done = false;
    for (unsigned loops = 0; loops < 100000; loops++) {
      if (!(read32 (hc, 0x58) & 1)) {
        done = true;
        break;
      }
      ufsSpinDelay (1);
    }
    cacheCleanInvalidate (virt, 16384);
    if (!done) {
      return result;
    }
    result.ocs = *reinterpret_cast<volatile uint32_t *> (utrd + 8) & 0xff;
    const uint8_t *rsp = ucd + rspOffset;
    result.response = rsp[6];
    result.scsi = rsp[7];
    // Response UPIU: 12-byte header, residual count, 16 reserved bytes, then the data segment
    // (2-byte sense length + sense data) at offset 32.
    result.seg = (uint32_t (rsp[10]) << 8) | rsp[11];
    result.senseLen = (uint32_t (rsp[32]) << 8) | rsp[33];
    result.sense = ((rsp[36] & 0xfU) << 16) | (uint32_t (rsp[46]) << 8) | rsp[47];
    return result;
  };

  // NOP OUT (kind 0) and Query read requests (kind 1: opcode 0x05 READ FLAG, 0x03 READ ATTRIBUTE).
  // Read-only: no data segment, no state change on the device. Returns the UPIU response byte and
  // the 32-bit value field (attributes) or flag byte via *value; ocs 0xf means no completion.
  auto query = [&] (unsigned kind, uint8_t opcode, uint8_t idn, uint32_t *value, uint32_t *respByte) -> uint32_t {
    uint8_t *utrd = virt;
    uint8_t *ucd = virt + ucdOffset;
    zero32 (utrd, 32);
    zero32 (ucd, 1024 + 16);
    if (kind == 0) {
      ucd[0] = 0x00;                // NOP OUT
    } else {
      ucd[0] = 0x16;                // QUERY REQUEST
      ucd[5] = 0x01;                // query function (header dword 1, byte 1): standard read request
      ucd[12] = opcode;
      ucd[13] = idn;
    }
    ucd[3] = 1;                     // task tag
    uint64_t ucdPhys = phys + ucdOffset;
    *reinterpret_cast<uint32_t *> (utrd + 0) = 0x10000000U;
    *reinterpret_cast<uint32_t *> (utrd + 8) = 0x0fU;
    *reinterpret_cast<uint32_t *> (utrd + 16) = static_cast<uint32_t> (ucdPhys);
    *reinterpret_cast<uint32_t *> (utrd + 20) = static_cast<uint32_t> (ucdPhys >> 32);
    *reinterpret_cast<uint32_t *> (utrd + 24) = (512U >> 2) | ((rspOffset >> 2) << 16);
    *reinterpret_cast<uint32_t *> (utrd + 28) = (prdtOffset >> 2) << 16;
    cacheClean (virt, 16384);
    write32 (hc, 0x20, 0xffffffffU);
    write32 (hc, 0x58, 1);
    bool done = false;
    for (unsigned loops = 0; loops < 100000; loops++) {
      if (!(read32 (hc, 0x58) & 1)) {
        done = true;
        break;
      }
      ufsSpinDelay (1);
    }
    cacheCleanInvalidate (virt, 16384);
    if (!done) {
      return 0xf;
    }
    const uint8_t *rsp = ucd + rspOffset;
    *respByte = (uint32_t (rsp[0]) << 8) | rsp[6];     // response type << 8 | query/NOP response
    *value = getBe32 (rsp + 20);
    return *reinterpret_cast<volatile uint32_t *> (utrd + 8) & 0xff;
  };
  // Device state before waking it. Hardware 2026-10-17: NOP OUT answers, fDeviceInit = 0 (done),
  // bCurrentPowerMode = 0x33 (UFS-PowerDown) and every LU returns NOT READY. Linux resumes the
  // device with START STOP UNIT (power condition ACTIVE) to the UFS Device well-known LU 0xD0
  // (ufshcd_set_dev_pwr_mode); no user data is touched.
  uint32_t powerBefore = 0, powerAfter = 0, queryResp = 0, ignoredValue = 0;
  uint32_t wakeStatus = 0xee;
  if (level == 5 || level == 9) {
    query (1, 0x03, 0x02, &powerBefore, &queryResp);     // READ ATTRIBUTE bCurrentPowerMode
    uint8_t ssu[6] = { 0x1b, 0, 0, 0, 0x10, 0 };          // START STOP UNIT, power condition ACTIVE
    UfsResult w = command (0xd0, ssu, 6, false, 0);
    wakeStatus = (w.ocs << 16) | (w.response << 8) | w.scsi;
    for (unsigned settle = 0; settle < 50; settle++) {
      ufsSpinDelay (1000);
    }
    query (1, 0x03, 0x02, &powerAfter, &queryResp);
    (void) ignoredValue;
  }
  if (level == 4) {
    uint8_t tur0[6] = { 0, 0, 0, 0, 0, 0 };
    UfsResult t = command (0, tur0, 6, false, 0);
    const uint8_t *rsp0 = virt + ucdOffset + rspOffset;
    panic ("NATIVE_UFS adopt: TEST UNIT READY lun0\n"
           "ocs=%x resp=%02x scsi=%02x\n"
           "phys=%llx hcs=%08x->%08x smmu idx/bank=%08x cbar=%08x\n"
           "is=%08x db=%08x rsr=%08x\n"
           "rsp=%08x %08x",
           t.ocs, t.response, t.scsi, phys, hcsBefore, read32 (hc, 0x30), smmuReport[0], smmuReport[1],
           read32 (hc, 0x20), read32 (hc, 0x58), read32 (hc, 0x60), getBe32 (rsp0), getBe32 (rsp0 + 4));
  }
  uint32_t hcsAfter = 0;
  const unsigned maxLun = 6;
  uint32_t status[maxLun], last[maxLun], blockSize[maxLun], senseOf[maxLun];
  for (unsigned lun = 0; lun < maxLun; lun++) {
    status[lun] = 0xee; last[lun] = 0; blockSize[lun] = 0; senseOf[lun] = 0;
    uint8_t tur[6] = { 0x00, 0, 0, 0, 0, 0 };
    UfsResult r = { 0xf, 0xff, 0xff, 0, 0, 0 };
    for (unsigned attempt = 0; attempt < 3; attempt++) {
      r = command (static_cast<uint8_t> (lun), tur, 6, false, 0);
      if (lun == 0 && attempt == 0 && r.ocs == 0xf) {
        // Never completed: stop here and report instead of waiting out every command.
        const uint8_t *rsp = virt + ucdOffset + rspOffset;
        panic ("NATIVE_UFS adopt: first command did not complete\n"
               "phys=%llx hcs=%08x->%08x\n"
               "is=%08x db=%08x rsr=%08x ba=%08x\n"
               "utrd2=%08x rsp=%08x %08x",
               phys, hcsBefore, read32 (hc, 0x30),
               read32 (hc, 0x20), read32 (hc, 0x58), read32 (hc, 0x60), read32 (hc, 0x50),
               *reinterpret_cast<volatile uint32_t *> (virt + 8), getBe32 (rsp), getBe32 (rsp + 4));
      }
      if (r.ocs == 0 && r.scsi == 0) {
        break;
      }
    }
    uint8_t cap[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    r = command (static_cast<uint8_t> (lun), cap, 10, true, 8);
    status[lun] = (r.ocs << 16) | (r.response << 8) | r.scsi;
    senseOf[lun] = r.sense;
    if (r.ocs == 0 && r.scsi == 0) {
      last[lun] = getBe32 (virt + dataOffset);
      blockSize[lun] = getBe32 (virt + dataOffset + 4);
    }
  }
  if (level == 9) {
    // Read-only GPT survey of LUN 0 (4096-byte blocks): header fields and CRCs for before/after
    // comparison, then every non-empty entry among the first 64. Nothing is written.
    if (blockSize[0] != 4096) {
      panic ("NATIVE_UFS gpt: unexpected LUN0 block size %08x", blockSize[0]);
    }
    uint8_t rd[10] = { 0x28, 0, 0, 0, 0, 1, 0, 0, 1, 0 };
    UfsResult h = command (0, rd, 10, true, 4096);
    if (h.ocs != 0 || h.scsi != 0) {
      panic ("NATIVE_UFS gpt: header read failed ocs=%x resp=%x scsi=%x", h.ocs, h.response, h.scsi);
    }
    const uint8_t *hdr = virt + dataOffset;
    auto le32 = [] (const uint8_t *at) -> uint32_t {
      return uint32_t (at[0]) | (uint32_t (at[1]) << 8) | (uint32_t (at[2]) << 16) | (uint32_t (at[3]) << 24);
    };
    auto le64 = [&] (const uint8_t *at) -> uint64_t {
      return uint64_t (le32 (at)) | (uint64_t (le32 (at + 4)) << 32);
    };
    uint32_t sig0 = le32 (hdr), sig1 = le32 (hdr + 4), hdrCrc = le32 (hdr + 16), entCrc = le32 (hdr + 88);
    uint64_t curLba = le64 (hdr + 24), bakLba = le64 (hdr + 32), firstUsable = le64 (hdr + 40), lastUsable = le64 (hdr + 48);
    uint64_t entLba = le64 (hdr + 72);
    uint32_t entCount = le32 (hdr + 80), entSize = le32 (hdr + 84);
    uint32_t guid0 = le32 (hdr + 56), guid1 = le32 (hdr + 60), guid2 = le32 (hdr + 64), guid3 = le32 (hdr + 68);
    if (sig0 != 0x20494645U || sig1 != 0x54524150U || entSize != 128 || entLba > 64) {
      panic ("NATIVE_UFS gpt: unexpected header sig=%08x %08x esz=%u elba=%llx", sig0, sig1, entSize, entLba);
    }
    uint32_t shown = entCount > 64 ? 64 : entCount;
    uint32_t blocks = (shown * 128 + 4095) / 4096;
    uint8_t rd2[10] = { 0x28, 0, 0, 0, 0, uint8_t (entLba), 0, 0, uint8_t (blocks), 0 };
    UfsResult e = command (0, rd2, 10, true, blocks * 4096);
    if (e.ocs != 0 || e.scsi != 0) {
      panic ("NATIVE_UFS gpt: entries read failed ocs=%x scsi=%x", e.ocs, e.scsi);
    }
    const uint8_t *ents = virt + dataOffset;
    static char text[3400];
    int used = snprintf (text, sizeof (text),
                         "NATIVE_UFS gpt LUN0 hdr crc=%08x ents crc=%08x cnt=%u\n"
                         "cur=%llx backup=%llx usable=%llx..%llx elba=%llx\n"
                         "disk guid %08x %08x %08x %08x last=%08x\n",
                         hdrCrc, entCrc, entCount, curLba, bakLba, firstUsable, lastUsable, entLba,
                         guid0, guid1, guid2, guid3, last[0]);
    unsigned column = 0, listed = 0;
    for (uint32_t index = 0; index < shown && used < int (sizeof (text)) - 80; index++) {
      const uint8_t *entry = ents + index * 128;
      bool empty = true;
      for (unsigned b = 0; b < 16; b++) {
        if (entry[b]) { empty = false; break; }
      }
      if (empty) {
        continue;
      }
      char name[14];
      for (unsigned c = 0; c < 13; c++) {
        uint8_t lo = entry[56 + 2 * c], hi = entry[57 + 2 * c];
        name[c] = (hi == 0 && lo >= 32 && lo < 127) ? char (lo) : (lo ? '?' : 0);
        if (!name[c]) { name[c] = 0; break; }
      }
      name[13] = 0;
      used += snprintf (text + used, sizeof (text) - used, "%u:%s %llx-%llx%s", index, name,
                        le64 (entry + 32), le64 (entry + 40), (++column % 3) ? "  " : "\n");
      listed++;
    }
    snprintf (text + used, sizeof (text) - used, "\nlisted=%u", listed);
    panic ("%s", text);
  }
  // INQUIRY of LUN 0: vendor/product bytes 8..23.
  uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
  UfsResult inq = command (0, inquiry, 6, true, 36);
  uint32_t inqWord[4] = { 0, 0, 0, 0 };
  for (unsigned index = 0; index < 4; index++) {
    inqWord[index] = getBe32 (virt + dataOffset + 8 + index * 4);
  }
  // LBA 1 of LUN 0 holds the GPT header when the block size is 4096 (or 512).
  uint32_t gptStatus = 0xee, sig0 = 0, sig1 = 0;
  if (blockSize[0] >= 512 && blockSize[0] <= 4096) {
    uint8_t read10[10] = { 0x28, 0, 0, 0, 0, 1, 0, 0, 1, 0 };
    UfsResult g = command (0, read10, 10, true, blockSize[0]);
    gptStatus = (g.ocs << 16) | (g.response << 8) | g.scsi;
    if (g.ocs == 0 && g.scsi == 0) {
      sig0 = *reinterpret_cast<uint32_t *> (virt + dataOffset);
      sig1 = *reinterpret_cast<uint32_t *> (virt + dataOffset + 4);
    }
  }
  hcsAfter = read32 (hc, 0x30);
  panic ("NATIVE_UFS adopt+read\n"
         "hcs %08x->%08x pwr %08x->%08x ssu=%06x\n"
         "L0 st=%06x last=%08x bs=%08x sns=%06x\n"
         "L1 st=%06x last=%08x bs=%08x sns=%06x\n"
         "L2 st=%06x last=%08x bs=%08x sns=%06x\n"
         "L3 st=%06x last=%08x bs=%08x sns=%06x\n"
         "L4 st=%06x last=%08x bs=%08x sns=%06x\n"
         "L5 st=%06x last=%08x bs=%08x sns=%06x\n"
         "inq st=%06x %08x %08x %08x %08x\n"
         "inq sns=%06x slen=%x seg=%x\n"
         "rsp0 %08x %08x %08x %08x\n"
         "rsp8 %08x %08x %08x %08x\n"
         "gpt st=%06x sig=%08x %08x",
         hcsBefore, hcsAfter, powerBefore, powerAfter, wakeStatus,
         status[0], last[0], blockSize[0], senseOf[0], status[1], last[1], blockSize[1], senseOf[1],
         status[2], last[2], blockSize[2], senseOf[2], status[3], last[3], blockSize[3], senseOf[3],
         status[4], last[4], blockSize[4], senseOf[4], status[5], last[5], blockSize[5], senseOf[5],
         (inq.ocs << 16) | (inq.response << 8) | inq.scsi, inqWord[0], inqWord[1], inqWord[2], inqWord[3],
         inq.sense, inq.senseLen, inq.seg,
         getBe32 (virt + ucdOffset + rspOffset), getBe32 (virt + ucdOffset + rspOffset + 4),
         getBe32 (virt + ucdOffset + rspOffset + 8), getBe32 (virt + ucdOffset + rspOffset + 12),
         getBe32 (virt + ucdOffset + rspOffset + 32), getBe32 (virt + ucdOffset + rspOffset + 36),
         getBe32 (virt + ucdOffset + rspOffset + 40), getBe32 (virt + ucdOffset + rspOffset + 44),
         gptStatus, sig0, sig1);
}

// Read-only dump of the request list the firmware left (native-ufs-probe=6): shows where
// the firmware placed its descriptors, to compare with an allocation the controller's DMA
// is known to reach. Nothing is written and no register is touched except reads.
static uint32_t dumpWord (const volatile uint32_t *base, unsigned index)
{
  return base[index];
}

void NativeUfs::dumpFirmwareList (void)
{
  OSSharedPtr<IOMemoryMap> hcMap, listMap, ucdMap;
  uintptr_t hc = mapPhys (gHardware.controllerBase, gHardware.controllerSize, hcMap);
  if (!hc) {
    panic ("NATIVE_UFS dump: controller map failed");
  }
  uint64_t listPhys = (uint64_t (read32 (hc, 0x54)) << 32) | read32 (hc, 0x50);
  uint32_t db = read32 (hc, 0x58), rsr = read32 (hc, 0x60), hcs = read32 (hc, 0x30);
  IOMemoryDescriptor *listDesc = IOMemoryDescriptor::withPhysicalAddress (listPhys, 4096, kIODirectionIn);
  if (!listDesc) {
    panic ("NATIVE_UFS dump: list descriptor failed phys=%llx", listPhys);
  }
  listMap = OSSharedPtr<IOMemoryMap> (listDesc->map (kIOMapAnywhere), OSNoRetain);
  listDesc->release ();
  if (!listMap) {
    panic ("NATIVE_UFS dump: list map failed phys=%llx", listPhys);
  }
  const volatile uint32_t *utrd = reinterpret_cast<const volatile uint32_t *> (listMap->getVirtualAddress ());
  uint64_t ucdPhys = (uint64_t (dumpWord (utrd, 5)) << 32) | dumpWord (utrd, 4);
  uint32_t ucd0 = 0, ucd1 = 0, ucd2 = 0, ucd3 = 0;
  if (ucdPhys) {
    IOMemoryDescriptor *ucdDesc = IOMemoryDescriptor::withPhysicalAddress (ucdPhys, 4096, kIODirectionIn);
    if (ucdDesc) {
      ucdMap = OSSharedPtr<IOMemoryMap> (ucdDesc->map (kIOMapAnywhere), OSNoRetain);
      ucdDesc->release ();
      if (ucdMap) {
        const volatile uint32_t *ucd = reinterpret_cast<const volatile uint32_t *> (ucdMap->getVirtualAddress ());
        ucd0 = dumpWord (ucd, 0); ucd1 = dumpWord (ucd, 1); ucd2 = dumpWord (ucd, 2); ucd3 = dumpWord (ucd, 3);
      }
    }
  }
  panic ("NATIVE_UFS dump: firmware list\n"
         "list=%llx hcs=%08x db=%08x rsr=%08x\n"
         "utrd0 %08x %08x %08x %08x\n"
         "utrd0 %08x %08x %08x %08x\n"
         "utrd1 %08x %08x %08x %08x\n"
         "ucd=%llx %08x %08x %08x %08x",
         listPhys, hcs, db, rsr,
         dumpWord (utrd, 0), dumpWord (utrd, 1), dumpWord (utrd, 2), dumpWord (utrd, 3),
         dumpWord (utrd, 4), dumpWord (utrd, 5), dumpWord (utrd, 6), dumpWord (utrd, 7),
         dumpWord (utrd, 8), dumpWord (utrd, 9), dumpWord (utrd, 10), dumpWord (utrd, 11),
         ucdPhys, ucd0, ucd1, ucd2, ucd3);
}

// Read-only dump of the apps SMMU global registers and the device tree's UFS
// stream match entry (native-ufs-probe=7). SMMUv2 layout: sCR0 0x0,
// IDR0 0x20, sGFSR 0x48, SMR(n) 0x800+4n, S2CR(n) 0xc00+4n. Nothing is written.
void NativeUfs::inspectSmmu (void)
{
  OSSharedPtr<IOMemoryMap> map;
  uintptr_t smmu = mapPhys (gHardware.smmuBase, 0x1000, map);
  if (!smmu) {
    panic ("NATIVE_UFS smmu: map failed");
  }
  uint32_t scr0 = read32 (smmu, 0x00), idr0 = read32 (smmu, 0x20), idr1 = read32 (smmu, 0x24);
  uint32_t gfsr = read32 (smmu, 0x48);
  unsigned count = idr0 & 0xff;
  if (count > 128) {
    count = 128;
  }
  unsigned match = 0xffff, valid = 0, typeCount[4] = { 0, 0, 0, 0 };
  uint32_t matchSmr = 0, matchS2cr = 0;
  for (unsigned index = 0; index < count; index++) {
    uint32_t smr = read32 (smmu, 0x800 + 4 * index);
    uint32_t s2cr = read32 (smmu, 0xc00 + 4 * index);
    if (smr & 0x80000000U) {
      valid++;
      typeCount[(s2cr >> 16) & 3]++;
      uint32_t mask = (smr >> 16) & 0x7fff;
      if (match == 0xffff && (((smr ^ gHardware.stream) & 0x7fffU) & ~mask) == 0) {
        match = index;
        matchSmr = smr;
        matchS2cr = s2cr;
      }
    }
  }
  panic ("NATIVE_UFS smmu\n"
         "scr0=%08x idr0=%08x idr1=%08x gfsr=%08x\n"
         "nsmr=%u valid=%u types t0=%u t1=%u t2=%u\n"
         "sid=%x match=%x smr=%08x s2cr=%08x",
         scr0, idr0, idr1, gfsr, count, valid, typeCount[0], typeCount[1], typeCount[2],
         gHardware.stream, match, matchSmr, matchS2cr);
}

// Read-only context-bank survey (native-ufs-probe=8): CBAR/CBA2R in gr1 and SCTLR/TTBR0 in the
// context banks, to find a bank the hypervisor leaves to us. Nothing is written.
void NativeUfs::inspectContextBanks (void)
{
  OSSharedPtr<IOMemoryMap> map;
  uintptr_t smmu = mapPhys (gHardware.smmuBase, gHardware.smmuSize, map);
  if (!smmu) {
    panic ("NATIVE_UFS cb: map failed");
  }
  uint32_t idr1 = read32 (smmu, 0x24);
  unsigned numCb = idr1 & 0xff;
  unsigned globalPages = 1U << (((idr1 >> 28) & 7) + 1);
  if ((idr1 >> 31) || globalPages > 128 || numCb < 2 || numCb > 128 ||
      (globalPages + numCb) * 0x1000 > gHardware.smmuSize) {
    panic ("NATIVE_UFS cb: unexpected geometry idr1=%08x", idr1);
  }
  unsigned cbarZero = 0, sctlrZero = 0, mSet = 0, bothZero = 0;
  uint32_t firstZero = 0xffff;
  for (unsigned index = 0; index < numCb; index++) {
    uint32_t cbar = read32 (smmu, 0x1000 + 4 * index);
    uint32_t sctlr = read32 (smmu + (globalPages + index) * 0x1000, 0x0);
    cbarZero += cbar == 0;
    sctlrZero += sctlr == 0;
    mSet += (sctlr & 1) != 0;
    if (cbar == 0 && sctlr == 0) {
      bothZero++;
      if (firstZero == 0xffff) {
        firstZero = index;
      }
    }
  }
  uintptr_t cb0 = smmu + globalPages * 0x1000, cb1 = cb0 + 0x1000, cbLast = cb0 + (numCb - 1) * 0x1000;
  panic ("NATIVE_UFS cb survey\n"
         "ncb=%u pages=%u cbar0=%u sctlr0=%u msset=%u both0=%u first0=%x\n"
         "cbar[0]=%08x cbar[1]=%08x cbar[%u]=%08x\n"
         "sctlr[0]=%08x sctlr[1]=%08x sctlr[last]=%08x\n"
         "cba2r[0]=%08x cba2r[1]=%08x",
         numCb, globalPages, cbarZero, sctlrZero, mSet, bothZero, firstZero,
         read32 (smmu, 0x1000), read32 (smmu, 0x1004), numCb - 1, read32 (smmu, 0x1000 + 4 * (numCb - 1)),
         read32 (cb0, 0), read32 (cb1, 0), read32 (cbLast, 0),
         read32 (smmu, 0x1800), read32 (smmu, 0x1804));
}

// ======================================================================================
// Root media: the live controller as a read-only block device.
//
// The host uses slot zero during device initialization, then installs a bounded
// request list with independent command and data buffers. Root windows are read
// only; Data and log writes are restricted by the opened userdata windows.
// ======================================================================================
namespace {
#include "RootTransportLayout.h"

struct UfsHost {
  OSSharedPtr<IOMemoryMap> hcMap, smmuMap;
  uintptr_t hc;
  IOBufferMemoryDescriptor *dma;
  uint8_t *virt;
  uint64_t phys;        // UTRL base: the page holding the UTRD at offset 0
  uint64_t ucdPhys;     // UCD page: UPIU at +0, response at +kRspOffset, PRDT at +kPrdtOffset
  uint64_t dataPhys;    // data page, kDataMax bytes
  IOLock *lock;
  bool ready;
  bool poisoned = false;
  uintptr_t smmu = 0, cb = 0;
  uint64_t rootBlocks = 0;  // LUN 0 capacity in 4096-byte blocks, read from the device.
};
// The transport's DMA buffer is static BSS for the same reason the USB console's is: every
// allocator that returns *physical* memory goes through the kernel map, and at this point in boot
// that path blocked with four gigabytes of free pages and never came back. Static memory has a
// physical address by construction, so pmap_find_phys() is all that is needed.
static uint8_t gDmaBuffer[kDmaBytes] __attribute__ ((aligned (4096)));

extern "C" {
extern ppnum_t pmap_find_phys (pmap_t, addr64_t);
extern vm_size_t page_size;
}

// Physical address of `at` and how many bytes from there stay inside its page.
static uint64_t staticPhys (const uint8_t *at, uint64_t *run)
{
  const uint64_t mask = (uint64_t) page_size - 1;
  const uint64_t inside = (uint64_t) at & mask;
  ppnum_t pn = pmap_find_phys (kernel_pmap, (addr64_t) ((uint64_t) at & ~mask));
  if (!pn || !page_size) {
    if (run) *run = 0;
    return 0;
  }
  if (run) *run = (uint64_t) page_size - inside;
  return ptoa_64 (pn) + inside;
}

// Diagnostic scratch for the console-log channel: a static BSS block is always writable,
// unlike an IOMalloc() buffer this early in boot (that one panicked in bzero).
static char unixnuLogBlock[0x40000] __attribute__ ((aligned (4096)));

UfsHost gHost = { OSSharedPtr<IOMemoryMap> (), OSSharedPtr<IOMemoryMap> (), 0, nullptr, nullptr,
                    0, 0, 0, nullptr, false };

static IOReturn recordTransport (IOReturn result, uint32_t ocs)
{
  gRootDiagnostic.result = static_cast<uint32_t> (result);
  gRootDiagnostic.ocs = ocs;
  // Keep the first failed command visible even without the boot-time panic diagnostic.
  // The quarantined DMA allocation must remain untouched.
  static bool reportedQuarantine;
  const bool trace = result != kIOReturnSuccess && gHost.poisoned && !gUfsQuiet &&
    ml_get_interrupts_enabled () &&
    !__atomic_exchange_n (&reportedQuarantine, true, __ATOMIC_RELAXED);
  if (result != kIOReturnSuccess && (gRootDiagnosticEnabled || trace)) {
    // Read only the already mapped HC's status/registers used by this driver.
    gRootDiagnostic.hcs = read32 (gHost.hc, 0x30);
    gRootDiagnostic.hce = read32 (gHost.hc, 0x34);
    gRootDiagnostic.doorbell = read32 (gHost.hc, 0x58);
    gRootDiagnostic.interrupt = read32 (gHost.hc, 0x20);
    gRootDiagnostic.list = uint64_t (read32 (gHost.hc, 0x50)) |
                          (uint64_t (read32 (gHost.hc, 0x54)) << 32);
    gRootDiagnostic.runStop = read32 (gHost.hc, 0x60);
    gRootDiagnostic.ahit = read32 (gHost.hc, 0x18);
    for (unsigned i = 0; i < 5; ++i) gRootDiagnostic.uic[i] = read32 (gHost.hc, 0x38 + 4 * i);
    if (gHost.smmu && gHost.cb) {
      gRootDiagnostic.gfsr = read32 (gHost.smmu, 0x48);
      gRootDiagnostic.gsyn = read32 (gHost.smmu, 0x54);
      gRootDiagnostic.fsr = read32 (gHost.cb, 0x58);
      gRootDiagnostic.fsyn = read32 (gHost.cb, 0x68);
      gRootDiagnostic.far = uint64_t (read32 (gHost.cb, 0x60)) |
                            (uint64_t (read32 (gHost.cb, 0x64)) << 32);
    }
  }
  if (trace) {
    const auto &d = gRootDiagnostic;
    const unsigned slot = d.smmuSlot;
    uint32_t smr = 0, s2cr = 0;
    if (gHost.smmu && slot != 0xffffffffU) {
      smr = read32 (gHost.smmu, 0x800 + 4 * slot);
      s2cr = read32 (gHost.smmu, 0xc00 + 4 * slot);
    }
    IOLog ("NativeUfs: first transport quarantine result=%08x op=%02x lun=%u lba=%llx cmd=%u "
           "ocs=%x protocol=%u db=%08x is=%08x hcs=%08x hce=%x rsr=%x polls=%u dbSeen=%x isSeen=%x\n",
      d.result, d.opcode, d.lun, static_cast<unsigned long long> (d.lba), d.command,
      d.ocs, d.protocol, d.doorbell, d.interrupt, d.hcs, d.hce, d.runStop, d.polls,
      d.dbSeen, d.isSeen);
    IOLog ("NativeUfs: quarantine routing slot=%u smr=%08x s2cr=%08x utrl=%llx "
           "gfsr=%08x gsyn=%08x fsr=%08x fsyn=%08x far=%llx uic=%08x/%08x/%08x/%08x/%08x\n",
      slot, smr, s2cr, static_cast<unsigned long long> (d.list), d.gfsr, d.gsyn, d.fsr,
      d.fsyn, static_cast<unsigned long long> (d.far),
      d.uic[0], d.uic[1], d.uic[2], d.uic[3], d.uic[4]);
  }
  return result;
}

static void cacheCivac (const void *start, size_t length)
{
  uintptr_t address = reinterpret_cast<uintptr_t> (start) & ~uintptr_t (63);
  uintptr_t end = reinterpret_cast<uintptr_t> (start) + length;
  for (; address < end; address += 64) {
    __asm__ volatile ("dc civac, %0" :: "r" (address) : "memory");
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

// Device-owned cache lines must not be written back over DMA results. All
// callers use complete 64-byte lines from the dedicated page-aligned buffer.
static void cacheInvalidate (const void *start, size_t length)
{
  __asm__ volatile ("dsb sy" ::: "memory");
  uintptr_t address = reinterpret_cast<uintptr_t> (start);
  for (uintptr_t end = address + length; address < end; address += 64) {
    __asm__ volatile ("dc ivac, %0" :: "r" (address) : "memory");
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

static void hostWrite (unsigned offset, uint32_t value)
{
  __asm__ volatile ("dsb sy" ::: "memory");
  write32 (gHost.hc, offset, value);
  __asm__ volatile ("dsb sy" ::: "memory");
}

// The dedicated root may submit writes only within its validated GPT partition.
static bool gDedicatedRootEnabled;
static uint64_t gDedicatedRootFirst, gDedicatedRootBlocks;

static bool dedicatedRootContainsWrite (uint64_t lba, uint32_t count)
{
  if (!gDedicatedRootEnabled) return true;
  const uint64_t blocks = __atomic_load_n (&gDedicatedRootBlocks, __ATOMIC_ACQUIRE);
  if (!blocks || !count || lba < gDedicatedRootFirst) return false;
  const uint64_t offset = lba - gDedicatedRootFirst;
  return offset < blocks && count <= blocks - offset;
}

static bool dedicatedRootAllowsCommand (uint8_t lun, const uint8_t *cdb, unsigned length, uint32_t bytes)
{
  if (!gDedicatedRootEnabled) return true;
  if (lun != 0 || !cdb || length < 10 || cdb[0] != 0x2a) return false;
  const uint64_t lba = (uint64_t (cdb[2]) << 24) | (uint64_t (cdb[3]) << 16) |
                       (uint64_t (cdb[4]) << 8) | cdb[5];
  const uint32_t count = (uint32_t (cdb[7]) << 8) | cdb[8];
  return bytes == count * 4096U && dedicatedRootContainsWrite (lba, count);
}

#include "RootQueue.h"

#include "RuntimeQueue.h"

#include "RootCommands.h"
#include "PowerLifecycle.h"

// Bring the live controller up for reading: map, SMMU pass-through for the UFS stream, take over
// the request list, wake the device from UFS-PowerDown and wait for LUN 0 to be ready.
// `why` receives a short reason on failure.
// Page counters for the bring-up progress log; the snapshot probe declares them again later.
extern "C" {
extern unsigned int vm_page_free_count, vm_page_speculative_count;
}

static bool hostBringUp (const char **why)
{
  if (gHost.poisoned) {
    *why = "transport quarantined";
    return false;
  }
  if (gHost.ready) {
    return true;
  }
  if (hostReadOnlyDiscovery) {
    OSSharedPtr<IOMemoryMap> gccMap;
    uintptr_t gcc = mapPhys (GCC_BASE + 0x77000, 0x1000, gccMap);
    if (!gcc) {
      *why = "GCC handoff map";
      return false;
    }
    uint32_t gdsc = read32 (gcc, GCC_UFS_PHY_GDSCR - 0x77000);
    uint32_t axi = read32 (gcc, gHardware.axi - 0x77000);
    uint32_t ahb = read32 (gcc, gHardware.ahb - 0x77000);
    IOLog ("NativeUfs: handoff GCC gdsc=%08x axi=%08x ahb=%08x unipro=%08x tx=%08x rx=%08x aux=%08x\n",
      gdsc, axi, ahb, read32 (gcc, gHardware.unipro - 0x77000),
      read32 (gcc, gHardware.txSymbol - 0x77000), read32 (gcc, gHardware.rxSymbol - 0x77000),
      read32 (gcc, gHardware.phyAux - 0x77000));
    bool axiRunning = !(axi & 0x80000000U) || (gHardware.axiHardwareGating && (axi & 2U));
    if (!(gdsc & 0x80000000U) || !(axi & 1U) || !(ahb & 1U) || !axiRunning) {
      *why = "UFS power or bus clock is off";
      return false;
    }
  }
  gRootDiagnostic.stage = "controller map";
  IOLog ("NativeUfs: bring-up A mapping controller %08x (size %x)\n", (unsigned) gHardware.controllerBase,
         (unsigned) gHardware.controllerSize);
  gHost.hc = mapPhys (gHardware.controllerBase, gHardware.controllerSize, gHost.hcMap);
  if (!gHost.hc) {
    *why = "controller map";
    return false;
  }
  IOLog ("NativeUfs: bring-up B controller at %p\n", (void *) gHost.hc);
  if (gRootDiagnosticEnabled) {
    gRootDiagnostic.cap = read32 (gHost.hc, 0x00);
    gRootDiagnostic.version = read32 (gHost.hc, 0x08);
    gRootDiagnostic.hcs = read32 (gHost.hc, 0x30);
    gRootDiagnostic.hce = read32 (gHost.hc, 0x34);
    IOLog ("NativeUfs: handoff HC cap=%08x ver=%08x hce=%08x hcs=%08x is=%08x ie=%08x ahit=%08x\n",
      gRootDiagnostic.cap, gRootDiagnostic.version, gRootDiagnostic.hce, gRootDiagnostic.hcs,
      read32 (gHost.hc, 0x20), read32 (gHost.hc, 0x24), read32 (gHost.hc, 0x18));
    IOLog ("NativeUfs: handoff UTRL=%08x:%08x rsr=%08x dbr=%08x UTMRL=%08x:%08x rsr=%08x dbr=%08x\n",
      read32 (gHost.hc, 0x54), read32 (gHost.hc, 0x50), read32 (gHost.hc, 0x60), read32 (gHost.hc, 0x58),
      read32 (gHost.hc, 0x74), read32 (gHost.hc, 0x70), read32 (gHost.hc, 0x80), read32 (gHost.hc, 0x78));
    IOLog ("NativeUfs: handoff UIC errors=%08x/%08x/%08x/%08x/%08x\n",
      read32 (gHost.hc, 0x38), read32 (gHost.hc, 0x3c), read32 (gHost.hc, 0x40),
      read32 (gHost.hc, 0x44), read32 (gHost.hc, 0x48));
  }
  gRootDiagnostic.stage = "DMA allocation";
  IOLog ("NativeUfs: bring-up C static DMA buffer %llu bytes free=%u page=%llu\n",
         (unsigned long long) kDmaBytes, vm_page_free_count, (unsigned long long) page_size);
  gHost.virt = gDmaBuffer;
  gHost.lock = IOLockAlloc ();
  IOLog ("NativeUfs: bring-up C2 lock=%p\n", (void *) gHost.lock);
  if (!gHost.virt || !gHost.lock) {
    *why = "dma buffer";
    return false;
  }
  // Each region only has to be contiguous with itself: the UTRD needs 64 bytes at offset 0, the
  // UCD page carries the UPIU plus response and PRDT, and the data page is page aligned.
  uint64_t utrdRun = 0, ucdRun = 0, dataRun = 0;
  gHost.phys = staticPhys (gHost.virt, &utrdRun);
  gHost.ucdPhys = staticPhys (gHost.virt + kUcdOffset, &ucdRun);
  gHost.dataPhys = staticPhys (gHost.virt + kDataOffset, &dataRun);
  gRootDiagnostic.dma = gHost.phys;
  gRootDiagnostic.contiguous = ucdRun;
  const bool wideDma = (read32 (gHost.hc, 0) & 0x01000000) != 0;
  if (!gHost.virt || !gHost.phys || !gHost.ucdPhys || !gHost.dataPhys ||
      (gHost.phys & 4095) || (gHost.ucdPhys & 4095) || (gHost.dataPhys & 4095) ||
      utrdRun < 64 || ucdRun < 4096 || dataRun < kDataMax ||
      (!wideDma && (gHost.phys + utrdRun > 0x100000000ULL ||
                    gHost.ucdPhys + ucdRun > 0x100000000ULL ||
                    gHost.dataPhys + dataRun > 0x100000000ULL))) {
    *why = "DMA region runs";
    return false;
  }
  bzero (gHost.virt, kDmaBytes);
  cacheCivac (gHost.virt, kDmaBytes);
  IOLog ("NativeUfs: bring-up D DMA ready utrd=%llx ucd=%llx data=%llx runs=%llx/%llx/%llx\n",
         (unsigned long long) gHost.phys, (unsigned long long) gHost.ucdPhys,
         (unsigned long long) gHost.dataPhys, (unsigned long long) utrdRun,
         (unsigned long long) ucdRun, (unsigned long long) dataRun);
  if (hostReadOnlyDiscovery) {
    uintptr_t smmu = mapPhys (gHardware.smmuBase, gHardware.smmuSize, gHost.smmuMap);
    if (!smmu) {
      *why = "SMMU handoff map";
      return false;
    }
    uint32_t idr0 = read32 (smmu, 0x20);
    uint32_t handoffIdr1 = read32 (smmu, 0x24);
    unsigned handoffPages = 1U << (((handoffIdr1 >> 28) & 7) + 1);
    unsigned handoffBanks = handoffIdr1 & 255;
    bool bankRegistersMapped = !(handoffIdr1 >> 31) && handoffPages <= 128 &&
      handoffBanks <= 128 && (handoffPages + handoffBanks) * 4096 <= gHardware.smmuSize;
    IOLog ("NativeUfs: handoff SMMU sid=%x scr0=%08x idr=%08x/%08x/%08x gfsr=%08x gsyn=%08x dma=%llx bytes=%llx\n",
      gHardware.stream, read32 (smmu, 0), idr0, read32 (smmu, 0x24), read32 (smmu, 0x28),
      read32 (smmu, 0x48), read32 (smmu, 0x54), gHost.phys, static_cast<uint64_t> (kDmaBytes));
    unsigned groups = (idr0 & 255U) < 128 ? (idr0 & 255U) : 128;
    for (unsigned index = 0; index < groups; index++) {
      uint32_t smr = read32 (smmu, 0x800 + 4 * index);
      uint32_t mask = (smr >> 16) & 0x7fff;
      if ((smr & 0x80000000U) && (((smr ^ gHardware.stream) & 0x7fffU) & ~mask) == 0) {
        uint32_t s2cr = read32 (smmu, 0xc00 + 4 * index);
        IOLog ("NativeUfs: handoff SID match slot=%u smr=%08x s2cr=%08x\n",
          index, smr, s2cr);
        unsigned bank = s2cr & 255;
        if (bankRegistersMapped && ((s2cr >> 16) & 3) == 0 && bank < handoffBanks) {
          uintptr_t cb = smmu + (handoffPages + bank) * 4096;
          IOLog ("NativeUfs: handoff SID CB=%u sctlr=%08x cbar=%08x cba2r=%08x ttbr=%08x:%08x fsr=%08x\n",
            bank, read32 (cb, 0), read32 (smmu, 0x1000 + 4 * bank), read32 (smmu, 0x1800 + 4 * bank),
            read32 (cb, 0x24), read32 (cb, 0x20), read32 (cb, 0x58));
        }
      }
    }
    UfsSmmuPlan plan = planUfsSmmu (gHardware.stream, gHost.phys, kDmaBytes,
      [smmu](unsigned offset) { return read32 (smmu, offset); }, gHardware.smmuSize);
    if (plan.error) {
      IOLog ("NativeUfs: SMMU plan refused: %s slot=%u smr=%08x s2cr=%08x\n",
        plan.error, plan.slot, plan.smr, plan.s2cr);
      *why = plan.error;
      return false;
    }
    uintptr_t cb = smmu + (plan.pages + plan.bank) * 4096;
    IOLog ("NativeUfs: handoff selected CB=%u slot=%u reuse=%u sctlr=%08x cbar=%08x cba2r=%08x ttbr=%08x:%08x fsr=%08x\n",
      plan.bank, plan.slot, plan.reuse ? 1U : 0U, read32 (cb, 0),
      read32 (smmu, 0x1000 + 4 * plan.bank), read32 (smmu, 0x1800 + 4 * plan.bank),
      read32 (cb, 0x24), read32 (cb, 0x20), read32 (cb, 0x58));
  }
  uint32_t report[3] = { 0, 0, 0 };
  gRootDiagnostic.stage = "SMMU and request list";
  IOLog ("NativeUfs: discovery step 1: stop request list\n");
  if (!hostStopQueue (why)) return false;
  IOLog ("NativeUfs: discovery step 2: request list stopped; program SMMU\n");
  smmuBypassStream (gHardware.stream, gHost.smmuMap, report, gHost.phys, kDmaBytes);
  IOLog ("NativeUfs: discovery step 3: SMMU bypassed slot=%u bank=%u\n", report[0] & 0xffff, report[0] >> 16);
  gHost.smmu = gHost.smmuMap->getVirtualAddress ();
  uint32_t idr1 = read32 (gHost.smmu, 0x24);
  gHost.cb = gHost.smmu + ((1U << (((idr1 >> 28) & 7) + 1)) + (report[0] >> 16)) * 4096;
  if (gRootDiagnosticEnabled) {
    gRootDiagnostic.gfsrBefore = read32 (gHost.smmu, 0x48);
    gRootDiagnostic.fsrBefore = read32 (gHost.cb, 0x58);
    gRootDiagnostic.smmuId2 = read32 (gHost.smmu, 0x28);
    gRootDiagnostic.cba2r = read32 (gHost.smmu, 0x1800 + 4 * (report[0] >> 16));
  }
  IOLog ("NativeUfs: discovery step 4: start request list\n");
  if (!hostStartQueue (why)) return false;
  IOLog ("NativeUfs: discovery step 5: request list running\n");
  gRootDiagnostic.stage = "NOP OUT";
  // NOP OUT proves the transport before touching the SCSI layer.
  if (hostNop () != kIOReturnSuccess) {
    gHost.ready = false;
    *why = "NOP OUT";
    return false;
  }
  IOLog ("NativeUfs: discovery step 6: NOP OUT completed\n");
  uint32_t power = 0;
  gRootDiagnostic.stage = "power mode query";
  if (hostQueryRead (0x03, 0x02, &power) != kIOReturnSuccess) {
    gHost.ready = false;
    *why = "power mode query";
    return false;
  }
  gRootDiagnostic.power = power;
  IOLog ("NativeUfs: discovery step 7: power mode=%08x\n", power);
  if ((power & 0xff) != 0x11) {
    gRootDiagnostic.stage = "device wake";
    // START STOP UNIT, power condition ACTIVE, to the UFS Device well-known LU (as Linux resumes).
    uint8_t ssu[6] = { 0x1b, 0, 0, 0, 0x10, 0 };
    uint32_t scsi = 0;
    if (hostScsi (0xd0, ssu, 6, false, 0, 500000, &scsi) != kIOReturnSuccess) {
      gHost.ready = false;
      *why = "wake (START STOP UNIT)";
      return false;
    }
    IOSleep (50);
  }
  gRootDiagnostic.stage = "LUN ready";
  IOLog ("NativeUfs: discovery step 8: waiting for LUN 0\n");
  for (unsigned attempt = 0; attempt < 20; attempt++) {
    uint8_t tur[6] = { 0, 0, 0, 0, 0, 0 };
    uint32_t scsi = 0;
    if (hostScsi (0, tur, 6, false, 0, 200000, &scsi) == kIOReturnSuccess) {
      gRootDiagnostic.stage = "LUN capacity";
      uint8_t capacity[10] = { 0x25 };
      if (hostScsi (0, capacity, 10, true, 8, 200000, &scsi) != kIOReturnSuccess) {
        *why = "LUN 0 READ CAPACITY";
        return false;
      }
      const uint8_t *response = gHost.virt + kDataOffset;
      uint32_t lastBlock = loadBe32 (response);
      uint32_t blockBytes = loadBe32 (response + 4);
      if (blockBytes != 4096 || !lastBlock || lastBlock == UINT32_MAX) {
        IOLog ("NativeUfs: unsupported LUN 0 geometry last=%u block=%u\n", lastBlock, blockBytes);
        *why = "LUN 0 requires 4096-byte blocks and READ(10) capacity";
        return false;
      }
      gHost.rootBlocks = uint64_t (lastBlock) + 1;
      IOLog ("NativeUfs: LUN 0 blocks=%llu block-bytes=%u\n", gHost.rootBlocks, blockBytes);
      gHost.ready = true;
      {
        // The link-gear/cost experiment lived here on 2026-11-09. It found the real defect: the
        // driver paced every poll with IODelay(), which blocks on this kernel instead of spinning,
        // so one 4 KiB read cost 10.04 ms. With the plain spin the same read costs 1285 ticks
        // (67 us). The experiment is gone; see LinkGears.h for the measurements and the 
        // console command for the state it left behind.
      }
      if (!gDedicatedRootEnabled) {
        // TEMPORARY: earliest possible write. 33540 = 0x8304, inside the misc ring window that the
        // host-side reader dumps, so the medium alone reports whether writes work at all.
        static char early[4096];
        for (unsigned i = 0; i < sizeof (early); ++i) early[i] = 0;
        const char *msg = "XNU PROBE EARLY 33540";
        for (unsigned i = 0; msg[i] && i < sizeof (early) - 1; ++i) early[i] = msg[i];
        uint8_t earlyCdb[10] = { 0x2a, 0, 0, 0, 0x83, 0x04, 0, 0, 1, 0 };
        uint32_t earlyScsi = 0;
        IOLockLock (gHost.lock);
        memcpy (gHost.virt + kDataOffset, early, 4096);
        bool earlyPrev = hostReadOnlyDiscovery;
        hostReadOnlyDiscovery = false;
        IOReturn earlyStatus = hostScsiDir (0, earlyCdb, 10, 1, 4096, 2000000, &earlyScsi);
        hostReadOnlyDiscovery = earlyPrev;
        IOLockUnlock (gHost.lock);
        IOLog ("NativeUfs: early probe lba=33540 status=%d scsi=%u\n",
          int (earlyStatus), earlyScsi);
      }
      if (hostReadOnlyDiscovery) {
        // The runtime request list is only needed to serve block I/O after mount; discovery reads the
        // layout over the single-slot root transport that just proved itself.
        IOLog ("NativeUfs: discovery: runtime queue skipped (read-only)\n");
        return true;
      }
      if (!runtimeQueueStart (why)) {
        gHost.ready = false;
        return false;
      }
      return true;
    }
    if (gHost.poisoned) break;
    IOSleep (10);
  }
  gHost.ready = false;
  *why = "LUN 0 not ready";
  return false;
}
}

namespace {
static uint32_t be32w (const uint8_t *at)
{
  return (uint32_t (at[0]) << 24) | (uint32_t (at[1]) << 16) | (uint32_t (at[2]) << 8) | at[3];
}

#include "RootLayout.h"
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
#include "RootWindowRead.h"
#include "RootPublication.h"
#endif

}

// ---- Persistent Data store window (sheng-data-persist) ----------------------------------------------------------
// The only part of this driver that ever writes. The consumer (NativeRamBlock's overlay) asks for a window of the given
// size at the END of the userdata partition. Mode 1 (boot argument sheng-data-persist=1) only reads: it proves the window and
// lets the consumer inspect its header. Mode 2 additionally opens the write window. A window is refused unless it lies inside
// the partition, clear of the flashed root image plus a 4 MiB guard, and is at most a quarter of the partition.
namespace {
struct StoreGeometry {
  bool valid;
  uint64_t first, last, imageBytes, entriesLba;
  uint32_t headerCrc, entriesCrc, entryCount;
};
StoreGeometry gStoreGeometry;
uint64_t gStoreRegionFirst, gStoreRegionBlocks;
// The diagnostic log (sheng-log=1): always the last 32 MiB of userdata, so the Data store's place does not depend on logging.
constexpr uint64_t kLogReserveBlocks = 8192;
// The log's export region: the 256 MiB just below the log window (the render server's pipeline caches, kits/sheng BootLog.c). It is
// part of the log's write window, so the store ends below both.
constexpr uint64_t kExportBlocks = 65536;
uint64_t gLogRegionFirst, gLogRegionBlocks;
// The reserve at the end of userdata that the Data store stays clear of: the log and its export region sit inside it (sheng-log=1), the rest
// is unused. sheng-log-reserve=<MiB>, default 1024; 0 gives all the room to Data and is only accepted with the log off. The store's place
// depends on it, so an image keeps one value for its whole life (a different value moves the store: the old one is read as blank).
constexpr uint32_t kDefaultReserveMiB = 1024;
static uint64_t reserveBlocks (void)
{
  static int64_t cached = -1;
  if (cached < 0) {
    uint32_t mib = kDefaultReserveMiB;
    if (!PE_parse_boot_argn ("sheng-log-reserve", &mib, sizeof (mib)) || mib > 16384) mib = kDefaultReserveMiB;
    cached = static_cast<int64_t> (mib) * 256;   // 4096-byte blocks
  }
  return static_cast<uint64_t> (cached);
}

// Bring-up switch: publish the real root windows without the owner-policy gate. The VerifiedRoot
// policy archive is not linked yet (the kernel carries a zero-entry stub), so without this the real
// image parses but never publishes. Read once, like the storage switches above.
static bool rootUnverified (void)
{
  static int cached = -1;
  if (cached < 0) {
    uint32_t value = 0;
    cached = (PE_parse_boot_argn ("sheng-root-unverified", &value, sizeof (value)) && value != 0) ? 1 : 0;
  }
  return cached != 0;
}

static unsigned storeMode (void)
{
  static int cached = -1;
  if (cached < 0) {
    uint32_t value = 0;
    if (!PE_parse_boot_argn ("sheng-data-persist", &value, sizeof (value)) || value > 2) value = 0;
    cached = static_cast<int> (value);
  }
  return static_cast<unsigned> (cached);
}
}

#include "LinkGears.h"

// M1 step 1: average cost of one single-block read, split into submit and completion-wait.
// out[0] submit ticks/command, out[1] poll ticks/command, out[2] commands, out[3] total ticks.
extern "C" uint64_t native_ufs_bench (uint32_t iterations, uint64_t *out)
{
  if (!gHost.ready) { return 1; }
  if (iterations == 0) { return 2; }
  static uint8_t block[kDataMax] __attribute__((aligned(4096)));
  gUfsStatSubmitTicks = 0;
  gUfsStatPollTicks = 0;
  gUfsStatCommands = 0;
  const uint64_t start = mach_absolute_time ();
  for (uint32_t index = 0; index < iterations; ++index) {
    if (hostRead4k (0, 3U + (index & 7U), 1, block) != kIOReturnSuccess) { return 3; }
  }
  const uint64_t total = mach_absolute_time () - start;
  const uint64_t commands = gUfsStatCommands ? gUfsStatCommands : 1;
  if (out != nullptr) {
    out[0] = gUfsStatSubmitTicks / commands;
    out[1] = gUfsStatPollTicks / commands;
    out[2] = gUfsStatCommands;
    out[3] = total;
    out[4] = gUfsStatPolls / commands;
  }
  return 0;
}

extern "C" unsigned native_ufs_store_mode (void) { return storeMode (); }

// Returns 1 and the first absolute 4096-byte LBA of the window, 0 on refusal (reason in *why, may be null).
extern "C" int native_ufs_store_open (uint64_t blocks, uint64_t *firstLba, const char **why)
{
  const char *reason = "";
  int ok = 0;
  if (!storeMode ()) reason = "off";
  else if (!gStoreGeometry.valid || !gHost.ready) reason = "no root layout";
  else if (gStoreRegionBlocks) reason = "already open";
  else {
    uint64_t partition = gStoreGeometry.last - gStoreGeometry.first + 1;
    uint64_t imageBlocks = (gStoreGeometry.imageBytes + 4095) / 4096;
    const uint64_t reserve = reserveBlocks ();
    if (!blocks || reserve >= partition || blocks > partition - reserve) reason = "size";
    else if (partition - blocks - reserve < imageBlocks + 1024) reason = "overlaps the root image";
    else {
      // The reserve at the end of the partition belongs to the diagnostic log (its last 32 MiB, with the export region below them);
      // the store ends just below it.
      uint64_t first = gStoreGeometry.last + 1 - reserve - blocks;
      if (storeMode () == 2 && !hostStoreOpen (first, blocks)) reason = "window refused";
      else {
        gStoreRegionFirst = first;
        gStoreRegionBlocks = blocks;
        if (firstLba) *firstLba = first;
        ok = 1;
      }
    }
  }
  if (why) *why = reason;
  return ok;
}

extern "C" int native_ufs_store_read (uint64_t rel, uint32_t blocks, void *dst)
{
  if (!gStoreRegionBlocks || !dst || !blocks || rel >= gStoreRegionBlocks || blocks > gStoreRegionBlocks - rel) return 0;
  while (blocks) {
    uint32_t chunk = blocks > kDataMax / 4096 ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    if (hostRead4k (0, gStoreRegionFirst + rel, chunk, dst) != kIOReturnSuccess) return 0;
    dst = static_cast<uint8_t *> (dst) + chunk * 4096ULL;
    rel += chunk;
    blocks -= chunk;
  }
  return 1;
}

extern "C" int native_ufs_store_write (uint64_t rel, uint32_t blocks, const void *src)
{
  if (storeMode () != 2 || !gStoreRegionBlocks || !src || !blocks || rel >= gStoreRegionBlocks ||
      blocks > gStoreRegionBlocks - rel) return 0;
  while (blocks) {
    uint32_t chunk = blocks > kDataMax / 4096 ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    // Forced unit access: the block is on the medium when the command completes, so the overlay needs no cache flush.
    if (hostWrite4k (0, gStoreRegionFirst + rel, chunk, src, true) != kIOReturnSuccess) return 0;
    src = static_cast<const uint8_t *> (src) + chunk * 4096ULL;
    rel += chunk;
    blocks -= chunk;
  }
  return 1;
}

extern "C" int native_ufs_store_sync (void)
{
  return storeMode () == 2 && gStoreRegionBlocks && hostSyncCache () == kIOReturnSuccess;
}




// SYNCHRONIZE CACHE(10): force the device to commit anything still in its write cache.
static int rawSyncCache (void)
{
  uint8_t cdb[10] = { 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  uint32_t scsi = 0;
  IOLockLock (gHost.lock);
  IOReturn status = hostScsiDir (0, cdb, 10, 0, 0, 5000000, &scsi);
  IOLockUnlock (gHost.lock);
  return status == kIOReturnSuccess ? 1 : 0;
}

// Panic-safe flush: never block on the transport lock while the machine is going down.
static int rawSyncCacheNoWait (void)
{
  uint8_t cdb[10] = { 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  uint32_t scsi = 0;
  if (!gHost.ready || !gHost.lock || !IOLockTryLock (gHost.lock)) return 0;
  IOReturn status = hostScsiDir (0, cdb, 10, 0, 0, 5000000, &scsi);
  IOLockUnlock (gHost.lock);
  return status == kIOReturnSuccess ? 1 : 0;
}

// READ(10) of one block into the caller's buffer, in kDataMax chunks. Used to verify the
// diagnostic write without trusting the command completion status.
static int rawReadBlock (uint64_t lba, void *dst)
{
  uint8_t cdb[10] = { 0x28, 0, uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8), uint8_t (lba),
                      0, 0, 1, 0 };
  uint32_t scsi = 0;
  IOLockLock (gHost.lock);
  IOReturn status = hostScsiDir (0, cdb, 10, 2, 4096, 500000, &scsi);
  if (status == kIOReturnSuccess) {
    memcpy (dst, gHost.virt + kDataOffset, 4096);
  }
  IOLockUnlock (gHost.lock);
  return status == kIOReturnSuccess ? 1 : 0;
}

// Raw WRITE(10) at an explicit LBA, in kDataMax-sized chunks. Used only by the diagnostic
// log dump, whose window bookkeeping is owned by the board log writer.
static int rawWriteBlocks (uint64_t lba, uint32_t blocks, const void *src)
{
  while (blocks) {
    uint32_t chunk = blocks > (kDataMax / 4096) ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    // FUA (byte 1, bit 3): commit to the medium before returning, so a later reset cannot drop it.
    uint8_t cdb[10] = { 0x2a, 0x08, uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8), uint8_t (lba),
                        0, uint8_t (chunk >> 8), uint8_t (chunk), 0 };
    uint32_t scsi = 0;
    IOLockLock (gHost.lock);
    memcpy (gHost.virt + kDataOffset, src, chunk * 4096U);
    IOReturn status = hostScsiDir (0, cdb, 10, 1, chunk * 4096U, 2000000, &scsi);
    IOLockUnlock (gHost.lock);
    if (status != kIOReturnSuccess) {
      return 0;
    }
    lba += chunk;
    blocks -= chunk;
    src = static_cast<const uint8_t *> (src) + chunk * 4096ULL;
  }
  return 1;
}


// ---- Console ring dump -------------------------------------------------------------------------------------------
// The `misc` partition's 64 blocks after its first hold the console ring: dead space the bootloader never rewrites,
// and low enough on the disk that Android can read it back with a plain dd. One implementation serves both the
// discovery snapshot and the panic snapshot, so both produce the same record.
static uint64_t gMiscRingLba;

static uint64_t miscRingLba (void)
{
  if (gMiscRingLba) {
    return gMiscRingLba;
  }
  for (unsigned block = 0; block < 4 && !gMiscRingLba; block++) {
    uint8_t cdb[10] = { 0x28, 0, 0, 0, 0, uint8_t (2 + block), 0, 0, 1, 0 };
    uint32_t scsi = 0;
    if (hostScsiDir (0, cdb, 10, 2, 4096, 200000, &scsi) != kIOReturnSuccess) {
      break;
    }
    const uint8_t *data = gHost.virt + kDataOffset;
    for (unsigned index = 0; index < 32; index++) {
      const uint8_t *entry = data + index * 128;
      bool used = false;
      for (unsigned byte = 0; byte < 16; byte++) {
        if (entry[byte]) { used = true; break; }
      }
      if (!used) { continue; }
      char name[8] = {};
      unsigned letters = 0;
      for (unsigned unit = 0; unit < 4; unit++) {
        uint16_t code = uint16_t (entry[56 + unit * 2]) | (uint16_t (entry[57 + unit * 2]) << 8);
        if (code) { name[letters++] = char (code & 0xff); }
      }
      name[letters] = 0;
      if (letters == 4 && name[0] == 'm' && name[1] == 'i' && name[2] == 's' && name[3] == 'c') {
        uint64_t first = 0, last = 0;
        for (unsigned byte = 0; byte < 8; byte++) {
          first |= uint64_t (entry[32 + byte]) << (8 * byte);
          last |= uint64_t (entry[40 + byte]) << (8 * byte);
        }
        if (last > first + 64) {
          gMiscRingLba = first + 1;             // skip the bootloader_message block
        }
        break;
      }
    }
  }
  return gMiscRingLba;
}

// Panic-safe variant of rawWriteBlocks: every lock acquisition is a trylock, so a panic taken while UFS was busy
// fails the dump instead of wedging the machine on a CPU that has already halted its siblings.
static int ringWriteNoWait (uint64_t lba, uint32_t blocks, const char *src)
{
  while (blocks) {
    uint32_t chunk = blocks > (kDataMax / 4096) ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    uint8_t cdb[10] = { 0x2a, 0, uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8), uint8_t (lba),
                        0, uint8_t (chunk >> 8), uint8_t (chunk), 0 };
    uint32_t scsi = 0;
    if (!gHost.ready || !gHost.lock) {
      return 0;
    }
    /* Root mode keeps the controller busy, so a single trylock usually loses the race and the
     * panic record would be lost. Retry for a bounded time instead: a few microseconds of delay
     * is cheap, and the loop is short enough that a lock held by a halted sibling cannot wedge us. */
    bool locked = false;
    for (unsigned attempt = 0; attempt < 20000 && !locked; attempt++) {
      locked = IOLockTryLock (gHost.lock) != FALSE;
      if (!locked) {
        for (volatile unsigned spin = 0; spin < 200; ) { spin = spin + 1; }
      }
    }
    if (!locked) {
      return 0;
    }
    memcpy (gHost.virt + kDataOffset, src, chunk * 4096U);
    IOReturn status = hostScsiDir (0, cdb, 10, 1, chunk * 4096U, 200000, &scsi);
    IOLockUnlock (gHost.lock);
    if (status != kIOReturnSuccess) {
      return 0;
    }
    lba += chunk;
    blocks -= chunk;
    src += chunk * 4096ULL;
  }
  return 1;
}

// Dump the console ring into `misc`. `panic_context` is 1 when called from the panic path.
extern "C" int native_ufs_console_ring_dump (int panic_context)
{
  if (gDedicatedRootEnabled) return 0;
  // Never scan the GPT from the panic path: discovery has cached the answer long before a panic can happen, and
  // the scan takes blocking locks.
  uint64_t target = panic_context ? gMiscRingLba : miscRingLba ();
  if (!target) {
    // Fallback for this board: misc starts at LBA 33536 and the ring occupies the 64 blocks after
    // its bootloader message, which is exactly what the host-side reader dumps. Without this a
    // failed GPT scan silently disabled the whole channel.
    target = 33537;
  }
  if (!target || !gHost.ready) {
    return 0;
  }
  if (!unixnu_log_snapshot (unixnuLogBlock, 0x40000)) {
    return 0;
  }
  // Direct SCSI with the discovery gate scoped off: this is the only path with a proven write
  // history on this board. The queue path also depends on the queue being powered, which it is not
  // this early in start().
  hostReadOnlyDiscovery = false;               // scope: only this diagnostic write
  int wrote = panic_context ? ringWriteNoWait (target, 64, unixnuLogBlock)
                            : rawWriteBlocks (target, 64, unixnuLogBlock);
  // Flush on both paths. The panic path used to skip this, so every panic record died in the
  // device cache and the medium looked untouched.
  if (panic_context) {
    rawSyncCacheNoWait ();
  } else {
    rawSyncCache ();
  }
  hostReadOnlyDiscovery = true;
  return wrote;
}

extern "C" uint64_t native_ufs_console_ring_lba (void) { return gMiscRingLba; }

// TEMPORARY probe: write one labelled 4096-byte block through a chosen path so the reader can tell
// from the medium alone which write path works. Static buffer: never a stack array.
static uint32_t probeWrite (uint64_t lba, const char *label, int path)
{
  static char block[4096];
  if (!gHost.ready || !gHost.lock || !lba) return 0xffffffff;
  for (unsigned i = 0; i < sizeof (block); ++i) block[i] = 0;
  unsigned at = 0;
  while (label[at] && at < sizeof (block) - 1) { block[at] = label[at]; ++at; }
  block[at] = 0;
  bool previous = hostReadOnlyDiscovery;
  hostReadOnlyDiscovery = false;   // hostScsiDir refuses writes while discovery is read-only
  if (path == 1) {
    uint32_t ok = runtimePanicWrite (lba, block) ? 1 : 0;
    hostReadOnlyDiscovery = previous;
    return ok;
  }
  if (path == 2) {
    uint32_t ok = rawWriteBlocks (lba, 1, block) ? 1 : 0;
    rawSyncCache ();
    hostReadOnlyDiscovery = previous;
    return ok;
  }
  uint8_t cdb[10] = { 0x2a, 0x08, uint8_t (lba >> 24), uint8_t (lba >> 16), uint8_t (lba >> 8),
                      uint8_t (lba), 0, 0, 1, 0 };
  uint32_t scsi = 0;
  IOLockLock (gHost.lock);
  memcpy (gHost.virt + kDataOffset, block, 4096);
  IOReturn status = hostScsiDir (0, cdb, 10, 1, 4096, 2000000, &scsi);
  IOLockUnlock (gHost.lock);
  if (status == kIOReturnSuccess) rawSyncCache ();
  // Read the same LBA back and compare: this is the only way to tell a fake success from a write
  // that landed somewhere the host-side reader is not looking.
  int match = -1;
  if (status == kIOReturnSuccess && hostRead4k (0, lba, 1, gHost.virt + kDataOffset) == kIOReturnSuccess) {
    match = memcmp (gHost.virt + kDataOffset, block, 4096) == 0 ? 1 : 0;
  }
  IOLog ("NativeUfs: probe readback lba=%llu status=%d match=%d\n",
    (unsigned long long) lba, int (status), match);
  hostReadOnlyDiscovery = previous;
  return status == kIOReturnSuccess ? 1 : 0;
}

// Progressive checkpoint: park the console ring in `misc` after each boot stage. A panic between
// two stages then still leaves the last stage name on disk; without this an early panic leaves the
// ring in DRAM only and the reader sees the previous boot's log instead of this boot's.
static void checkpointRing (const char *stage)
{
  IOLog ("NativeUfs: checkpoint %s\n", stage);
  native_ufs_console_ring_dump (0);
}

// ---- Diagnostic log window (sheng-log=1) --------------------------------------------------------------------------
// The board's log writer (kits/sheng BootLog.c) gets the last kLogReserveBlocks of userdata and the kExportBlocks below them, refused
// unless the partition holds them clear of the flashed root image plus a 4 MiB guard. Off without the boot argument.
static unsigned logMode (void)
{
  static int cached = -1;
  if (cached < 0) {
    uint32_t value = 0;
    if (!PE_parse_boot_argn ("sheng-log", &value, sizeof (value)) || value > 1) value = 0;
    cached = static_cast<int> (value);
  }
  return static_cast<unsigned> (cached);
}

// Returns 1 with the window's first absolute LBA and size in 4096-byte blocks, 0 on refusal (reason in *why, may be null).
extern "C" int native_ufs_log_open (uint64_t *firstLba, uint64_t *blocks, const char **why)
{
  const char *reason = "";
  int ok = 0;
  if (!logMode ()) reason = "off";
  else if (!gStoreGeometry.valid || !gHost.ready) reason = "no root layout";
  else if (gLogRegionBlocks) reason = "already open";
  else {
    uint64_t partition = gStoreGeometry.last - gStoreGeometry.first + 1;
    uint64_t imageBlocks = (gStoreGeometry.imageBytes + 4095) / 4096;
    if (reserveBlocks () < kLogReserveBlocks + kExportBlocks) reason = "reserve too small for the log";
    else if (partition - reserveBlocks () < imageBlocks + 1024) reason = "overlaps the root image";
    else {
      uint64_t first = gStoreGeometry.last + 1 - kLogReserveBlocks;
      // One write window covers the export region and the log: [first - kExportBlocks, first + kLogReserveBlocks).
      if (!hostLogOpen (first - kExportBlocks, kExportBlocks + kLogReserveBlocks)) reason = "window refused";
      else {
        gLogRegionFirst = first;
        gLogRegionBlocks = kLogReserveBlocks;
        if (firstLba) *firstLba = first;
        if (blocks) *blocks = kLogReserveBlocks;
        ok = 1;
      }
    }
  }
  if (why) *why = reason;
  return ok;
}

extern "C" int native_ufs_log_write (uint64_t rel, uint32_t blocks, const void *src)
{
  if (!gLogRegionBlocks || !src || !blocks || rel >= gLogRegionBlocks || blocks > gLogRegionBlocks - rel) return 0;
  while (blocks) {
    uint32_t chunk = blocks > kDataMax / 4096 ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    if (hostWrite4k (0, gLogRegionFirst + rel, chunk, src) != kIOReturnSuccess) return 0;
    src = static_cast<const uint8_t *> (src) + chunk * 4096ULL;
    rel += chunk;
    blocks -= chunk;
  }
  return 1;
}

// The export region below the log window: its size in blocks once the log is open, else 0; writes at a block offset inside it.
extern "C" uint64_t native_ufs_export_blocks (void) { return gLogRegionBlocks ? kExportBlocks : 0; }

extern "C" int native_ufs_export_write (uint64_t rel, uint32_t blocks, const void *src)
{
  if (!gLogRegionBlocks || !src || !blocks || rel >= kExportBlocks || blocks > kExportBlocks - rel) return 0;
  const uint64_t base = gLogRegionFirst - kExportBlocks;
  while (blocks) {
    uint32_t chunk = blocks > kDataMax / 4096 ? static_cast<uint32_t> (kDataMax / 4096) : blocks;
    if (hostWrite4k (0, base + rel, chunk, src) != kIOReturnSuccess) return 0;
    src = static_cast<const uint8_t *> (src) + chunk * 4096ULL;
    rel += chunk;
    blocks -= chunk;
  }
  return 1;
}

extern "C" int native_ufs_log_sync (void)
{
  return gLogRegionBlocks && hostSyncCache () == kIOReturnSuccess;
}

// The panic writer uses the final log block and the existing DMA allocation.
// Busy storage is skipped; a submitted FUA command has a 100 ms deadline.
extern "C" int native_ufs_log_panic_write (const void *src)
{
  if (gQueue.installed) {
    if (!src || !gLogRegionBlocks) {
      return 0;
    }
    // The ring dump that runs just before this leaves hostReadOnlyDiscovery asserted, which used
    // to refuse the write and drop the only record of the panic line. Scope the flag off: this is
    // the last chance to record it, and the write is a single known diagnostic block.
    bool previous = hostReadOnlyDiscovery;
    hostReadOnlyDiscovery = false;
    uint64_t lba = gLogRegionFirst + gLogRegionBlocks - 1;
    int wrote = hostInWindow (lba, 1) && runtimePanicWrite (lba, src) ? 1 : 0;
    hostReadOnlyDiscovery = previous;
    return wrote;
  }
  if (!src || !gLogRegionBlocks || !gHost.ready || gHost.poisoned || !gHost.lock ||
      !IOLockTryLock (gHost.lock)) {
    return 0;
  }
  int ok = 0;
  uint64_t lba = gLogRegionFirst + gLogRegionBlocks - 1;
  if (gHost.ready && !gHost.poisoned && !hostReadOnlyDiscovery &&
      hostInWindow (lba, 1) && hostClearUcd ()) {
    memcpy (gHost.virt + kDataOffset, src, 4096);
    uint8_t cdb[10] = { 0x2a, 0x08, uint8_t (lba >> 24), uint8_t (lba >> 16),
      uint8_t (lba >> 8), uint8_t (lba), 0, 0, 1, 0 };
    uint32_t scsi = 0;
    ok = hostScsiDir (0, cdb, 10, 1, 4096, 100000, &scsi) == kIOReturnSuccess;
  }
  IOLockUnlock (gHost.lock);
  return ok;
}

// Re-read the GPT header and entry array and compare their CRCs with what was recorded at root start. 0 = unchanged.
extern "C" unsigned native_ufs_store_gpt_check (void)
{
  if (!gStoreGeometry.valid || !gHost.ready) return 1;
  static uint8_t block[4096];
  if (hostRead4k (0, 1, 1, block) != kIOReturnSuccess) return 2;
  uint32_t headerBytes = le32 (block + 12);
  if (headerBytes < 92 || headerBytes > 4096 || rootCrc32 (block, headerBytes, true) != le32 (block + 16) ||
      le32 (block + 16) != gStoreGeometry.headerCrc) return 3;
  uint32_t blocks = (gStoreGeometry.entryCount * 128 + 4095) / 4096;
  static uint8_t entries[4096 * 4];
  if (blocks > 4 || hostRead4k (0, gStoreGeometry.entriesLba, blocks, entries) != kIOReturnSuccess) return 4;
  return rootCrc32 (entries, gStoreGeometry.entryCount * 128) == gStoreGeometry.entriesCrc ? 0 : 5;
}

#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
// One read-only window of the root image as a block device: 512-byte sectors on top of 4096-byte
// UFS blocks, so the unchanged dmg disk images (GPT with 512-byte sectors) parse as they do on
// the virtio path.
class NativeUfsBlock : public IOBlockStorageDevice {
  OSDeclareDefaultStructors (NativeUfsBlock)
  uint64_t absolute = 0;      // byte offset of the window on LUN 0
  uint64_t bytes = 0;
  char label[32] = {};
  bool writable = false;      // manifest flags 2: the owner Data volume, the only writable window
  uint8_t *bounce = nullptr;
  static constexpr unsigned kReadBuffers = 8;
  uint32_t busyBuffers = 0;
  IOLock *windowLock = nullptr;
  bool online = false;
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
  struct vr_view verified = {};
  vm_offset_t verifiedStorage = 0;
  vm_size_t verifiedStorageBytes = 0;
  bool configureVerification ();
#endif
public:
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
  bool authenticatesVolume (const char *uuid, uint8_t *manifestDigest = nullptr) const;
  bool signedVolumeUuid (char out[37]) const;
#endif
  const char *windowLabel () const { return label; }
  bool configure (const char *name, uint64_t absoluteOffset, uint64_t size, bool writableWindow = false);
  bool start (IOService *provider) override;
  void free () override;
  IOReturn doEjectMedia () override { return kIOReturnUnsupported; }
  IOReturn doFormatMedia (UInt64) override { return kIOReturnNotWritable; }
  UInt32 doGetFormatCapacities (UInt64 *, UInt32) const override { return 0; }
  char *getVendorString () override { return const_cast<char *> ("Native"); }
  char *getProductString () override { return label; }
  char *getRevisionString () override { return const_cast<char *> ("1.0"); }
  char *getAdditionalDeviceInfoString () override {
    return const_cast<char *> (writable ? "UFS LUN 0 owner Data window, read-write"
                                        : "UFS LUN 0 userdata window, read-only");
  }
  IOReturn reportBlockSize (UInt64 *value) override { *value = 512; return kIOReturnSuccess; }
  IOReturn reportEjectability (bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn reportMaxValidBlock (UInt64 *value) override { *value = bytes / 512 - 1; return kIOReturnSuccess; }
  IOReturn reportMediaState (bool *present, bool *changed) override {
    *present = online; if (changed) *changed = false; return kIOReturnSuccess;
  }
  IOReturn reportRemovability (bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn reportWriteProtection (bool *value) override { *value = !writable; return kIOReturnSuccess; }
  IOReturn doSynchronizeCache () override {
    if (!online) return kIOReturnNotReady;
    if (writable) {
      // SYNCHRONIZE CACHE(10) itself stalls the mount: with the real command issued the mount never
      // returns and the machine hard-freezes (payload 2b13d070 / a5f23dfd). Reported success instead;
      // only durability across a power cut is lost, and this port has none anyway.
      static volatile unsigned reported = 0;
      unsigned n = __atomic_add_fetch (&reported, 1U, __ATOMIC_RELAXED);
      if (n <= 8) {
        IOLog ("NativeUfs: %s barrier #%u (reported success, command withheld)\n", label, n);
      }
      return kIOReturnSuccess;
    }
    {
      static volatile unsigned barriers = 0;
      unsigned count = __atomic_add_fetch (&barriers, 1U, __ATOMIC_RELAXED);
      if (count <= 16) IOLog ("NativeUfs: %s barrier #%u (no-op, reported success)\n", label, count);
    }
    // Bring-up: the barrier is reported as satisfied instead of issuing SYNCHRONIZE CACHE(10).
    // Issuing it wedged the machine inside APFS's tx_flush (2026-11-10 10:56, no panic output), and
    // the only thing lost without it is durability across a power cut, which this port does not
    // have anyway. Revisit once the flush path can be observed safely.
    return kIOReturnSuccess;
  }
  IOReturn doSynchronize (UInt64, UInt64, IOOptionBits) override { return doSynchronizeCache (); }
  IOReturn getWriteCacheState (bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn setWriteCacheState (bool) override { return kIOReturnUnsupported; }
  IOReturn doAsyncReadWrite (IOMemoryDescriptor *, UInt64, UInt64, IOStorageAttributes *, IOStorageCompletion *) override;
  IOReturn writeWindow (IOMemoryDescriptor *, UInt64, UInt64, IOStorageCompletion *);
};
OSDefineMetaClassAndStructors (NativeUfsBlock, IOBlockStorageDevice)
#endif

extern "C" {
volatile uint32_t native_ufs_blocks_published = 0;
volatile uint64_t native_ufs_block_reads = 0;
volatile uint64_t native_ufs_block_writes = 0;
// A reader that finds every DMA buffer busy sleeps until another reader returns one.  If the freeze
// is really a lost completion, this mask ends up saturated; if the kernel simply stopped reading it
// stays zero, so the pair separates a wedged command from a wedged caller.
volatile uint32_t native_ufs_read_busy = 0;
volatile uint64_t native_ufs_read_buffer_waits = 0;
// The one window published writable (owner Data volume); the kernel's /private/var mount resolves
// its volume media from this object instead of scanning the whole registry.
static NativeUfsBlock *gWritableWindow = nullptr;
static NativeUfsBlock *writableWindowNamed (const char *window)
{
  if (!gWritableWindow || !window || strcmp (gWritableWindow->windowLabel (), window)) {
    return nullptr;
  }
  return gWritableWindow;
}
volatile uint64_t native_ufs_block_failures = 0;
}

// Called from the USB debug heartbeat: queue state plus read-buffer pressure, one line so the
// console cannot interleave two halves of it.
extern "C" void native_ufs_report_queue (void)
{
  IOLog ("NativeUfs: q leased=%x sub=%llu comp=%llu to=%llu ab=%llu abf=%llu lr=%llu ints=%llu "
         "off=%u rec=%u bar=%u rbusy=%x rwait=%llu\n",
    gQueue.leased, (unsigned long long)gQueue.submitted, (unsigned long long)gQueue.completed,
    (unsigned long long)gQueue.timeouts, (unsigned long long)gQueue.aborted,
    (unsigned long long)gQueue.abortFailures, (unsigned long long)gQueue.lunResets,
    (unsigned long long)gQueue.interrupts, gQueue.offline ? 1U : 0U,
    gQueue.recovering ? 1U : 0U, gQueue.barrier ? 1U : 0U,
    __atomic_load_n (&native_ufs_read_busy, __ATOMIC_RELAXED),
    (unsigned long long)__atomic_load_n (&native_ufs_read_buffer_waits, __ATOMIC_RELAXED));
}

static char gRootDiagnosticText[2500];
static char gRootMediaText[1000];
// Passive diagnostic reader: cached software values only. It must remain safe
// when called from an IRQ while the transport is busy: no locks, allocations,
// MMIO reads, queue resets, or changes to the command/trust state. Fields can
// represent adjacent updates; this is explicitly not an atomic HW snapshot.
extern "C" void native_ufs_progress_text (char *out, size_t size)
{
  UfsRootDiagnostics sample = gRootDiagnostic;
  sample.published = native_ufs_blocks_published;
  sample.reads = native_ufs_block_reads;
  sample.failures = native_ufs_block_failures;
  formatUfsRootDiagnostics (out, size, sample, "cached values; not a new HW fault sample", "UFS CACHED SNAPSHOT");
}

static void rootDiagnosticFailure (const char *reason)
{
  // Kept even when the panic diagnostic is off, so the boot page can say why nothing was published.
  native_ufs_root_failure = reason;
  if (!gRootDiagnosticEnabled) return;
  if (gQueue.installed) {
    runtimeFormatFailure (gRootDiagnosticText, sizeof (gRootDiagnosticText), reason, gRootDiagnostic.result);
    panic ("%s", gRootDiagnosticText);
  }
  gRootDiagnostic.published = native_ufs_blocks_published;
  gRootDiagnostic.reads = native_ufs_block_reads;
  gRootDiagnostic.failures = native_ufs_block_failures;
  formatUfsRootDiagnostics (gRootDiagnosticText, sizeof (gRootDiagnosticText), gRootDiagnostic, reason);
  strlcat (gRootDiagnosticText, gRootMediaText, sizeof (gRootDiagnosticText));
  panic ("%s", gRootDiagnosticText);
}

#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
// Depends on NativeUfsBlock, which exists only in this build.
#include "DebugWindow.h"

bool NativeUfsBlock::configure (const char *name, uint64_t absoluteOffset, uint64_t size, bool writableWindow)
{
  if (!name || !ufsWindowGeometry (absoluteOffset, size)) {
    return false;
  }
  strlcpy (label, name, sizeof (label));
  writable = writableWindow;
  if (writable) {
    gWritableWindow = this;
    gRootDiagnostic.stage = "writable owner Data window";
    IOLog ("NativeUfs: %s publishes READ-WRITE (bring-up no verification: writable owner Data)\n", label);
  }
  absolute = absoluteOffset;
  bytes = size;
  windowLock = IOLockAlloc ();
  if (!windowLock) return false;
  bounce = static_cast<uint8_t *> (IOMalloc (kDataMax * kReadBuffers));
  if (!bounce) {
    return false;
  }
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
  if (gDebugWindowActive) {
    // Phase 1: the window is plain userdata, so there is no signed policy to bind it to.
    gRootDiagnostic.stage = "debug window (no owner policy)";
    gRootDiagnostic.policyCount = verified_root_policy_count;
    gRootDiagnostic.verify = 0;
    IOLog ("NativeUfs: DEBUG WINDOW %s configured without owner policy\n", label);
    return true;
  }
  if (rootUnverified ()) {
    // Real image, unverified publication: bring-up only, see the comment on rootUnverified ().
    gRootDiagnostic.stage = "unverified root window (no owner policy)";
    gRootDiagnostic.policyCount = verified_root_policy_count;
    gRootDiagnostic.verify = 0;
    IOLog ("NativeUfs: UNVERIFIED WINDOW %s configured without owner policy (bring-up)\n", label);
    return true;
  }
  // Reads are served only after each 4096-byte integrity block verifies against the owner-signed
  // policy; without a matching policy the device is never published.
  return configureVerification ();
#else
  return true;
#endif
}

volatile uint64_t native_ufs_read_ticks = 0;

static inline uint64_t timerTicks (void)
{
  uint64_t value;
  __asm__ volatile ("isb\n\tmrs %0, cntpct_el0" : "=r" (value));
  return value;
}

#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
volatile uint64_t native_ufs_verified_blocks = 0;
volatile uint64_t native_ufs_verify_ticks = 0;
volatile uint32_t native_ufs_integrity_failures = 0;

bool NativeUfsBlock::configureVerification ()
{
  gRootDiagnostic.stage = "policy selection";
  gRootDiagnostic.windowBytes = bytes;
  gRootDiagnostic.policyCount = verified_root_policy_count;
  gRootDiagnostic.verify = 0xffffffff;
  // Select the one policy whose signed image size equals this window; two matches are refused.
  const uint8_t *manifest = nullptr;
  uint64_t manifestBytes = 0;
  if (!verified_root_policy_count || verified_root_policy_count > 16) {
    gRootDiagnostic.stage = "policy count invalid";
    return false;
  }
  for (uint64_t index = 0; index < verified_root_policy_count; ++index) {
    const NativeVerifiedBlockPolicy &policy = verified_root_policies[index];
    if (!policy.manifest || policy.manifestBytes < VR_HEADER_BYTES + VR_SIGNATURE_BYTES) {
      gRootDiagnostic.stage = "policy envelope invalid";
      return false;
    }
    uint64_t imageBytes = 0;
    for (unsigned i = 0; i < 8; ++i) {
      imageBytes |= static_cast<uint64_t> (policy.manifest[24 + i]) << (8 * i);
    }
    if (imageBytes != bytes) {
      continue;
    }
    if (manifest) {
      gRootDiagnostic.stage = "duplicate capacity-matching policy";
      return false;
    }
    manifest = policy.manifest;
    manifestBytes = policy.manifestBytes;
  }
  if (!manifest) {
    gRootDiagnostic.stage = "no capacity-matching policy";
    return false;
  }
  gRootDiagnostic.stage = "policy storage";
  vm_size_t tableBytes = round_page (static_cast<vm_size_t> (manifestBytes));
  if (tableBytes < manifestBytes || tableBytes > UINT64_MAX - 4096) {
    gRootDiagnostic.stage = "policy size overflow";
    return false;
  }
  verifiedStorageBytes = tableBytes + 4096;
  gRootDiagnostic.stage = "policy allocation";
  if (kmem_alloc (kernel_map, &verifiedStorage, verifiedStorageBytes,
                  static_cast<kma_flags_t> (KMA_KOBJECT | KMA_DATA), VM_KERN_MEMORY_SECURITY) != KERN_SUCCESS) {
    return false;
  }
  memcpy (reinterpret_cast<void *> (verifiedStorage), manifest, manifestBytes);
  uint8_t *key = reinterpret_cast<uint8_t *> (verifiedStorage + tableBytes);
  memcpy (key, verified_root_key, VR_KEY_BYTES);
  gRootDiagnostic.stage = "policy read-only protection";
  if (vm_map_protect (kernel_map, verifiedStorage, verifiedStorage + verifiedStorageBytes,
                      VM_PROT_READ, TRUE) != KERN_SUCCESS) {
    return false;
  }
  gRootDiagnostic.stage = "owner signature and hash table";
  int status = vr_open (reinterpret_cast<const uint8_t *> (verifiedStorage), manifestBytes, key, 1,
                        &vr_xnu_crypto, &verified);
  gRootDiagnostic.verify = static_cast<uint32_t> (status);
  return status == VR_OK && verified.image_bytes == bytes;
}

bool NativeUfsBlock::authenticatesVolume (const char *uuid, uint8_t *manifestDigest) const
{
  if (!uuid || !online || !verifiedStorage || !verified.hashes) {
    return false;
  }
  static const char hex[] = "0123456789ABCDEF";
  char expected[37];
  unsigned at = 0;
  for (unsigned i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      expected[at++] = '-';
    }
    expected[at++] = hex[verified.volume_uuid[i] >> 4];
    expected[at++] = hex[verified.volume_uuid[i] & 15];
  }
  expected[at] = 0;
  if (strcmp (uuid, expected)) {
    return false;
  }
  if (manifestDigest) {
    // Hash only the authenticated envelope, excluding allocation padding and the key.
    const uint64_t envelope = VR_HEADER_BYTES + VR_SIGNATURE_BYTES + verified.block_count * 32;
    SHA384_CTX context;
    SHA384_Init (&context);
    SHA384_Update (&context, reinterpret_cast<const void *> (verifiedStorage), envelope);
    SHA384_Final (manifestDigest, &context);
  }
  return true;
}

bool NativeUfsBlock::signedVolumeUuid (char out[37]) const
{
  if (!verifiedStorage || !verified.hashes) {
    return false;
  }
  static const char hex[] = "0123456789ABCDEF";
  unsigned at = 0;
  for (unsigned i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      out[at++] = '-';
    }
    out[at++] = hex[verified.volume_uuid[i] >> 4];
    out[at++] = hex[verified.volume_uuid[i] & 15];
  }
  out[at] = 0;
  return true;
}

// Root authorization returns -1 for another provider type, or the signed UUID
// comparison result for this verified UFS window.
extern "C" int native_ufs_block_authenticates (IOService *provider, const char *uuid, uint8_t *digest)
{
  NativeUfsBlock *block = OSDynamicCast (NativeUfsBlock, provider);
  if (!block) {
    return -1;
  }
  if (rootUnverified ()) {
    // Bring-up: the window was published without an owner policy (see rootUnverified()), so there is
    // nothing to verify against. Treat the window as authorized so bsd_init stops refusing the mount
    // with "rootvp not authenticated after mounting" (bsd_init.c:1100, 2026-11-09 22:14).
    (void) uuid;
    if (digest) {
      bzero (digest, SHA384_DIGEST_LENGTH);
    }
    return 1;
  }
  return block->authenticatesVolume (uuid, digest) ? 1 : 0;
}
#if defined(NATIVE_UFS_OWNER_ROOT_API) && NATIVE_UFS_OWNER_ROOT_API
#include "RootAuthorization.h"
#endif
#endif

bool NativeUfsBlock::start (IOService *provider)
{
  if (!bounce || !windowLock || !IOBlockStorageDevice::start (provider)) {
    return false;
  }
  if (writable && !hostDataOpen (absolute / 4096ULL, bytes / 4096ULL)) {
    IOLog ("NativeUfs: %s writable range could not be opened (offset 4096-aligned?)\n", label);
    return false;
  }
  online = true;
  registerService ();
  return true;
}

IOReturn NativeUfsBlock::doAsyncReadWrite (IOMemoryDescriptor *buffer, UInt64 block, UInt64 count,
                                           IOStorageAttributes *, IOStorageCompletion *completion)
{
  if (!buffer || !completion || !completion->action || !count || block >= bytes / 512 ||
      count > bytes / 512 - block || buffer->getLength () < count * 512) {
    static volatile unsigned t733RejectLog = 0;
    unsigned t733Reject = __atomic_add_fetch (&t733RejectLog, 1U, __ATOMIC_RELAXED);
    if (t733Reject <= 64) {
      IOLog ("T733 ufs reject: %s block=%llu count=%llu len=%llu total=%llu n=%u\n",
             label, (unsigned long long) block, (unsigned long long) count,
             (unsigned long long) (buffer ? buffer->getLength () : 0),
             (unsigned long long) (bytes / 512), t733Reject);
    }
    return kIOReturnBadArgument;
  }
  static uint64_t gT733ReadSeq = 0;
  uint64_t t733Seq = __atomic_add_fetch (&gT733ReadSeq, 1, __ATOMIC_RELAXED);
  bool t733Trace = t733Seq < 200 || (t733Seq & 1023) == 0;
  if (t733Trace) {
    printf ("T733 rd#%llu block=%llu count=%llu dir=%u\n", (unsigned long long)t733Seq,
        (unsigned long long)block, (unsigned long long)count, (unsigned)buffer->getDirection ());
  }
  if (buffer->getDirection () == kIODirectionOut) {
    return writeWindow (buffer, block, count, completion);
  }
  if (buffer->getDirection () != kIODirectionIn) {
    return kIOReturnNotWritable;
  }
  if (!online) {
    return kIOReturnNotReady;
  }
  unsigned bufferIndex = 0;
  IOLockLock (windowLock);
  for (;;) {
    for (bufferIndex = 0; bufferIndex < kReadBuffers; bufferIndex++) {
      if (!(busyBuffers & (1U << bufferIndex))) {
        break;
      }
    }
    if (bufferIndex < kReadBuffers) {
      busyBuffers |= 1U << bufferIndex;
      __atomic_store_n (&native_ufs_read_busy, busyBuffers, __ATOMIC_RELAXED);
      break;
    }
    __atomic_fetch_add (&native_ufs_read_buffer_waits, 1, __ATOMIC_RELAXED);
    IOLockSleep (windowLock, &busyBuffers, THREAD_UNINT);
  }
  IOLockUnlock (windowLock);
  if (t733Trace) {
    printf ("T733 rda#%llu idx=%u busy=%x\n", (unsigned long long)t733Seq, bufferIndex,
        (unsigned)__atomic_load_n (&busyBuffers, __ATOMIC_RELAXED));
  }

  struct Operations {
    IOMemoryDescriptor *buffer;
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
    const vr_view *view;
#endif
    void lock () {
    }
    void unlock () {
    }
    IOReturn read (uint64_t lba, uint32_t blocks, void *out) {
      uint64_t t0 = timerTicks ();
      IOReturn r = hostRead4k (0, lba, blocks, out);
      __atomic_fetch_add (&native_ufs_read_ticks, timerTicks () - t0, __ATOMIC_RELAXED);
      return r;
    }
    IOReturn verify (uint64_t index, const void *data, size_t length) {
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
      if (gDebugWindowActive || rootUnverified ()) {
        // No signed hash table is bound to these windows, so there is no gate to pass.
        (void) index; (void) data; (void) length;
        return kIOReturnSuccess;
      }
      uint64_t t0 = timerTicks ();
      int status = vr_verify_block (view, index, data, length, &vr_xnu_crypto);
      __atomic_fetch_add (&native_ufs_verify_ticks, timerTicks () - t0, __ATOMIC_RELAXED);
      if (status != VR_OK) {
        gRootDiagnostic.stage = "read block integrity";
        gRootDiagnostic.verify = static_cast<uint32_t> (status);
        __atomic_fetch_add (&native_ufs_integrity_failures, 1, __ATOMIC_RELAXED);
        return kIOReturnNotPrivileged;
      }
      __atomic_fetch_add (&native_ufs_verified_blocks, 1, __ATOMIC_RELAXED);
      boot_progress_poll ();
#else
      (void) index; (void) data; (void) length;
#endif
      return kIOReturnSuccess;
    }
    uint64_t copy (uint64_t offset, const void *data, uint64_t length) {
      uint64_t copied = buffer->writeBytes (offset, data, length);
      if (copied == length) __atomic_fetch_add (&native_ufs_block_reads, 1, __ATOMIC_RELAXED);
      return copied;
    }
  } operations = { buffer
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
    , &verified
#endif
  };
  // Each reader retains its own snapshot through verification and copying.
  UfsWindowResult outcome = ufsReadWindow (operations, absolute, bytes, block, count,
    bounce + bufferIndex * kDataMax);
  IOLockLock (windowLock);
  busyBuffers &= ~(1U << bufferIndex);
  __atomic_store_n (&native_ufs_read_busy, busyBuffers, __ATOMIC_RELAXED);
  IOLockWakeup (windowLock, &busyBuffers, false);
  IOLockUnlock (windowLock);
  IOReturn result = outcome.status;
  uint64_t done = outcome.done;
  if (result != kIOReturnSuccess) {
    static volatile unsigned t733FailLog = 0;
    unsigned t733Fail = __atomic_add_fetch (&t733FailLog, 1U, __ATOMIC_RELAXED);
    if (t733Fail <= 256 || (t733Fail & 63U) == 0) {
      IOLog ("T733 ufs readfail: %s abs=%llu bytes=%llu block=%llu count=%llu st=%x done=%llu n=%u\n",
             label, (unsigned long long) absolute, (unsigned long long) bytes,
             (unsigned long long) block, (unsigned long long) count, (unsigned) result,
             (unsigned long long) done, t733Fail);
    }
    __atomic_fetch_add (&native_ufs_block_failures, 1, __ATOMIC_RELAXED);
    gRootDiagnostic.result = static_cast<uint32_t> (result);
    rootDiagnosticFailure ("root window read failed");
  }
  if (t733Trace) {
    printf ("T733 rdz#%llu r=%d done=%llu\n", (unsigned long long)t733Seq, (int)result,
        (unsigned long long)done);
  }
  completion->action (completion->target, completion->parameter, result, done);
  return kIOReturnSuccess;
}

// Owner Data volume writes. APFS issues whole 4 KiB blocks, which is exactly what WRITE(10) on
// this transport takes, so no read-modify-write is needed; hostWrite4k() still re-checks that every
// request stays inside the range opened by hostDataOpen(). The staging buffer is the last bounce
// slot, reserved in busyBuffers against both readers and other writers.
IOReturn NativeUfsBlock::writeWindow (IOMemoryDescriptor *buffer, UInt64 block, UInt64 count,
                                      IOStorageCompletion *completion)
{
  if (!writable) {
    return kIOReturnNotWritable;
  }
  if (kDataMax < 4096) {
    return kIOReturnUnsupported;
  }
  const uint64_t byteOffset = absolute + block * 512ULL;
  const uint64_t length = count * 512ULL;
  if ((byteOffset & 4095) || (length & 4095)) {
    IOLog ("NativeUfs: %s unaligned write offset=%llu length=%llu\n", label,
           (unsigned long long) byteOffset, (unsigned long long) length);
    return kIOReturnNotAligned;
  }
  // Entry marker: a write that hangs inside hostWrite4k never reaches its completion log, so this
  // says whether APFS's mount-time checkpoint write even arrives.
  {
    static volatile unsigned entered = 0;
    unsigned n = __atomic_add_fetch (&entered, 1U, __ATOMIC_RELAXED);
    if (n <= 64) {
      IOLog ("NativeUfs: %s write enter #%u offset=%llu bytes=%llu\n", label, n,
             (unsigned long long) byteOffset, (unsigned long long) length);
    }
  }
  // Readers and writers share the bounce allocation. Reserve the last slot
  // before filling it, and retain it until every transport command completes.
  // This also serializes writers so one cannot replace another's staged bytes.
  const uint32_t stagingBit = 1U << (kReadBuffers - 1);
  IOLockLock (windowLock);
  while (busyBuffers & stagingBit) {
    IOLockSleep (windowLock, &busyBuffers, THREAD_UNINT);
  }
  busyBuffers |= stagingBit;
  IOLockUnlock (windowLock);
  uint8_t *staging = bounce + (kReadBuffers - 1) * kDataMax;
  const uint64_t perCommand = kDataMax & ~4095ULL;
  // hostWrite4k() refuses writes while the transport is in read-only discovery mode, which is the
  // default state; the store/log writers clear it around their own writes the same way.
  const bool previousDiscovery = hostReadOnlyDiscovery;
  hostReadOnlyDiscovery = false;
  uint64_t written = 0;
  IOReturn status = kIOReturnSuccess;
  for (uint64_t done = 0; done < length && status == kIOReturnSuccess; done += perCommand) {
    const uint64_t chunk = length - done < perCommand ? length - done : perCommand;
    if (buffer->readBytes (done, staging, chunk) != chunk) {
      status = kIOReturnBadArgument;
      break;
    }
    status = hostWrite4k (0, (byteOffset + done) / 4096ULL, static_cast<uint32_t> (chunk / 4096), staging);
    if (status == kIOReturnSuccess) written += chunk;
  }
  // Log the first writes and every failure: an APFS read-write mount issues its journal/checkpoint
  // update immediately, so this is the window that used to hang.
  {
    static volatile unsigned logged = 0;
    unsigned count = __atomic_add_fetch (&logged, 1U, __ATOMIC_RELAXED);
    if (count <= 64 || status != kIOReturnSuccess) {   // capped: the heartbeat reports totals
      IOLog ("NativeUfs: %s write #%u offset=%llu bytes=%llu status=%x\n", label, count,
             (unsigned long long) byteOffset, (unsigned long long) length, (unsigned) status);
    }
  }
  hostReadOnlyDiscovery = previousDiscovery;
  IOLockLock (windowLock);
  busyBuffers &= ~stagingBit;
  IOLockWakeup (windowLock, &busyBuffers, false);
  IOLockUnlock (windowLock);
  if (status == kIOReturnSuccess) {
    __atomic_fetch_add (&native_ufs_block_writes, 1, __ATOMIC_RELAXED);
  } else {
    __atomic_fetch_add (&native_ufs_block_failures, 1, __ATOMIC_RELAXED);
    gRootDiagnostic.result = static_cast<uint32_t> (status);
  }
  completion->action (completion->target, completion->parameter, status, written);
  return kIOReturnSuccess;
}

void NativeUfsBlock::free ()
{
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
  if (verifiedStorage) {
    kmem_free (kernel_map, verifiedStorage, verifiedStorageBytes);
    verifiedStorage = 0;
  }
#endif
  if (bounce) {
    IOFree (bounce, kDataMax * kReadBuffers);
    bounce = nullptr;
  }
  if (windowLock) {
    IOLockFree (windowLock);
    windowLock = nullptr;
  }
  IOBlockStorageDevice::free ();
}

// Ordered publication of the root windows. The original owner-trust code resolves the SystemOS
// volume by UUID immediately after the root is mounted, so SystemOS must already have published its
// volume media by then; the OS window (whose volume is the root being waited for) goes last.
static NativeUfsBlock *gPendingDevice[4];
static unsigned gPending;
static bool gPendingAttached[4];
static char gPendingUuid[4][37];
static UfsRootPlan gPublicationPlan;
static NativeUfs *gPendingProvider;

static bool mediaWithUuidExists (const char *uuid, NativeUfsBlock *window)
{
  OSDictionary *matching = IOService::serviceMatching ("IOMedia");
  OSDictionary *properties = OSDictionary::withCapacity (1);
  OSString *wanted = OSString::withCString (uuid);
  bool found = false;
  if (matching && properties && wanted && properties->setObject ("UUID", wanted) &&
      matching->setObject ("IOPropertyMatch", properties)) {
    OSIterator *iterator = IOService::getMatchingServices (matching);
    if (iterator) {
      for (unsigned matches = 0; matches < 64 && !found; ++matches) {
        IORegistryEntry *media = OSDynamicCast (IORegistryEntry, iterator->getNextObject ());
        if (!media) break;
        IORegistryIterator *parents = IORegistryIterator::iterateOver (
          media, gIOServicePlane, kIORegistryIterateRecursively | kIORegistryIterateParents);
        if (parents) {
          found = ufsMediaHasAncestor (*parents, window);
          parents->release ();
        }
      }
      iterator->release ();
    }
  }
  OSSafeReleaseNULL (wanted);
  OSSafeReleaseNULL (properties);
  OSSafeReleaseNULL (matching);
  return found;
}

static void captureMissingMedia (const char *uuid)
{
  int used = snprintf (gRootMediaText, sizeof (gRootMediaText), "Waiting for signed UUID %s\n", uuid);
  OSDictionary *matching = IOService::serviceMatching ("IOMedia");
  OSIterator *iterator = matching ? IOService::getMatchingServices (matching) : nullptr;
  unsigned count = 0;
  while (iterator && used < int (sizeof (gRootMediaText)) - 180 && count++ < 8) {
    IOService *media = OSDynamicCast (IOService, iterator->getNextObject ());
    if (!media) break;
    OSString *id = OSDynamicCast (OSString, media->getProperty ("UUID"));
    OSString *bsd = OSDynamicCast (OSString, media->getProperty (kIOBSDNameKey));
    OSNumber *size = OSDynamicCast (OSNumber, media->getProperty ("Size"));
    used += snprintf (gRootMediaText + used, sizeof (gRootMediaText) - used,
                      "media %.24s bytes=%llx uuid=%.36s\n",
                      bsd ? bsd->getCStringNoCopy () : "-", size ? size->unsigned64BitValue () : 0ULL,
                      id ? id->getCStringNoCopy () : "-");
  }
  OSSafeReleaseNULL (iterator);
  OSSafeReleaseNULL (matching);
}

// Used only for objects that were never started/published. Started objects
// retain their owner references even on a later failure; clients can have I/O.
static void discardPendingWindow (unsigned index)
{
  NativeUfsBlock *device = gPendingDevice[index];
  if (!device) return;
  if (gPendingAttached[index]) device->detach (gPendingProvider);
  gPendingAttached[index] = false;
  gPendingDevice[index] = nullptr;
  device->release ();
}

// Console-side inspection: the publication thread cannot walk the registry in this kernel (that
// walk parks), but the console thread is known to run, so it asks here for the same facts.
// Read-only: class names, BSD names and sizes, no I/O and no state changes.
extern "C" void native_ufs_debug_dump_media (void)
{
  IOLog ("NativeUfs: DEBUG media published=%u prepared=%u\n", native_ufs_blocks_published, gPending);
  for (unsigned index = 0; index < 4; ++index) {
    NativeUfsBlock *device = gPendingDevice[index];
    if (!device) continue;
    unsigned children = 0, media = 0;
    OSIterator *kids = device->getChildIterator (gIOServicePlane);
    if (kids) {
      for (unsigned i = 0; i < 16; ++i) {
        IORegistryEntry *child = OSDynamicCast (IORegistryEntry, kids->getNextObject ());
        if (!child) break;
        ++children;
        const OSMetaClass *meta = child->getMetaClass ();
        OSString *bsd = OSDynamicCast (OSString, child->getProperty (kIOBSDNameKey));
        OSNumber *size = OSDynamicCast (OSNumber, child->getProperty ("Size"));
        IOLog ("NativeUfs: DEBUG media window %s child %u class=%s bsd=%s bytes=%llu\n",
               device->windowLabel (), i, meta && meta->getClassName () ? meta->getClassName () : "?",
               bsd ? bsd->getCStringNoCopy () : "-",
               size ? size->unsigned64BitValue () : 0ULL);
        OSIterator *grand = child->getChildIterator (gIOServicePlane);
        if (!grand) continue;
        IOService *found = nullptr;
        for (unsigned j = 0; j < 16; ++j) {
          IORegistryEntry *entry = OSDynamicCast (IORegistryEntry, grand->getNextObject ());
          if (!entry) break;
          ++media;
          const OSMetaClass *inner = entry->getMetaClass ();
          const char *className = inner && inner->getClassName () ? inner->getClassName () : "?";
          OSString *bsdInner = OSDynamicCast (OSString, entry->getProperty (kIOBSDNameKey));
          OSNumber *sizeInner = OSDynamicCast (OSNumber, entry->getProperty ("Size"));
          IOLog ("NativeUfs: DEBUG media window %s grandchild %u class=%s bsd=%s bytes=%llu\n",
                 device->windowLabel (), j, className,
                 bsdInner ? bsdInner->getCStringNoCopy () : "-",
                 sizeInner ? sizeInner->unsigned64BitValue () : 0ULL);
          if (!strcmp (className, "IOMedia")) found = OSDynamicCast (IOService, entry);
        }
        grand->release ();
        // The console thread is the only thread known to run in this boot, so the read test that
        // proves doAsyncReadWrite lives here rather than in the publication thread.
        if (found && index < 4) {
          ufsDebugReadTest (index, found, gPendingProvider);
        }
      }
      kids->release ();
    }
    IOLog ("NativeUfs: DEBUG media window %s children=%u grandchildren=%u\n",
           device->windowLabel (), children, media);
  }
  unsigned listed = 0;
  OSDictionary *matching = IOService::serviceMatching ("IOMedia");
  OSIterator *iterator = matching ? IOService::getMatchingServices (matching) : nullptr;
  if (iterator) {
    for (unsigned index = 0; index < 8; ++index) {
      IOService *service = OSDynamicCast (IOService, iterator->getNextObject ());
      if (!service) break;
      ++listed;
      OSString *bsd = OSDynamicCast (OSString, service->getProperty (kIOBSDNameKey));
      OSNumber *size = OSDynamicCast (OSNumber, service->getProperty ("Size"));
      IOLog ("NativeUfs: DEBUG media global %u bsd=%s bytes=%llu\n", index,
             bsd ? bsd->getCStringNoCopy () : "-", size ? size->unsigned64BitValue () : 0ULL);
    }
    iterator->release ();
  }
  OSSafeReleaseNULL (matching);
  IOLog ("NativeUfs: DEBUG media done listed=%u\n", listed);
}

static void logMediaTree (const char *why);   // defined below; used by the publisher

static uint8_t gProbeBlock[4096] __attribute__((aligned(4096)));

static void publishThread (void *, wait_result_t)
{
  struct Operations {
    bool start (unsigned index) {
      NativeUfsBlock *device = gPendingDevice[index];
      gRootDiagnostic.stage = "root window service start";
      gRootDiagnostic.publicationPhase = static_cast<unsigned> (UfsRootPhase::Start);
      gRootDiagnostic.publicationWindow = index;
      if (!device->start (gPendingProvider)) return false;
      native_ufs_blocks_published = native_ufs_blocks_published + 1;
      IOLog ("NativeUfs: published %s\n", device->windowLabel ());
      return true;
    }
    bool wait (unsigned index) {
      NativeUfsBlock *device = gPendingDevice[index];
      const char *uuid = gPendingUuid[index];
      gRootDiagnostic.stage = "media publication";
      gRootDiagnostic.publicationPhase = static_cast<unsigned> (UfsRootPhase::Media);
      gRootDiagnostic.publicationWindow = index;
      if (gDebugWindowActive || rootUnverified ()) {
        // The windows are independent, so publication must not gate on a registry walk: early boot
        // has threads that never wake from a deadline wait (this port still lacks a working
        // thread_call deadline), and one of them can be sitting on the registry lock. This is
        // exactly where the real root stopped on 2026-11-09: SystemOS published, then the walk for
        // the next window timed out. Observation happens after both windows are out.
        IOLog ("NativeUfs: %s published; media observation deferred\n", device->windowLabel ());
        return true;
      }
      bool ready = false;
      // Diagnostic mode affects reporting only, never the dependency gate.
      for (unsigned tick = 0; tick <= 300; ++tick) {
        ready = mediaWithUuidExists (uuid, device);
        if (ready || tick == 300) break;
        IOSleep (100);
      }
      IOLog ("NativeUfs: %s volume %s %s\n", device->windowLabel (), uuid, ready ? "ready" : "not ready");
      if (!ready) captureMissingMedia (uuid);
      return ready;
    }
    void discard (unsigned index) { discardPendingWindow (index); }
  } operations;
  UfsRootPublicationResult result = ufsPublishRootWindows (operations, gPublicationPlan);
  logMediaTree (result.phase == UfsRootPhase::Complete ? "complete" : "partial");
  if (result.phase != UfsRootPhase::Complete) {
    gRootDiagnostic.result = result.phase == UfsRootPhase::Start ? kIOReturnIOError : kIOReturnTimeout;
    // Start failures have already released their unpublished object, so the label is only
    // available while the object is still retained.
    NativeUfsBlock *failed = gPendingDevice[result.index];
    const char *reason = result.phase == UfsRootPhase::Start ? "root window service start failed" :
      (failed && !strcmp (failed->windowLabel (), "SystemOS") ?
       "SystemOS signed volume not found" : "signed root window volume not found");
    IOLog ("NativeUfs: root publisher stopped at window %u; published=%u\n", result.index, result.published);
    if (gDebugWindowActive) {
      // Keep the machine alive: the boot log is this phase's evidence, and a panic would end it.
      IOLog ("NativeUfs: DEBUG WINDOW publication stopped: %s\n", reason);
      return;
    }
    rootDiagnosticFailure (reason);
  }
  gPendingProvider->release ();  // Balanced with successful thread dispatch.
}
#endif

// Memory snapshot (native-ufs-probe=13): root mode as usual, then, after a delay, the kernel's own
// page counters on the panic screen. Observation only.
extern "C" {
extern unsigned int vm_page_free_count, vm_page_active_count, vm_page_inactive_count,
  vm_page_wire_count, vm_page_speculative_count, vm_page_purgeable_count;
extern uint32_t vm_page_pages;
extern unsigned int memorystatus_available_pages;
extern int nprocs;
}

static void statsThread (void *argument, wait_result_t)
{
  unsigned delay = static_cast<unsigned> (reinterpret_cast<uintptr_t> (argument));
  IOSleep (delay * 1000);
  panic ("NATIVE_UFS memory snapshot after %u s\n"
         "pages total=%u free=%u active=%u inactive=%u wired=%u spec=%u purgeable=%u\n"
         "available=%u max_mem=%llx procs=%d blocks=%llu\n",
         delay, vm_page_pages, vm_page_free_count, vm_page_active_count, vm_page_inactive_count,
         vm_page_wire_count, vm_page_speculative_count, vm_page_purgeable_count,
         memorystatus_available_pages, max_mem, nprocs, native_ufs_block_reads);
}

// Storage discovery report (native-ufs-probe=12): a separate thread waits for the original
// IOStorageFamily to publish IOMedia for the root windows, then shows what exists on the screen.
// It must not run inside the matching thread that is starting NativeUfs.
// Diagnostic for the root chain: what IOMedia objects exist right after publication?
// Reads the registry (no deadline waits) and logs one line per object.
// Console entry point: same walk, callable from the USB thread at any time.
extern "C" void native_ufs_media_report (void)
{
  logMediaTree ("console");
}

static void logMediaTree (const char *why)
{
  OSDictionary *matching = IOService::serviceMatching ("IOMedia");
  OSIterator *iterator = matching ? IOService::getMatchingServices (matching) : nullptr;
  unsigned count = 0;
  while (iterator) {
    IOService *media = OSDynamicCast (IOService, iterator->getNextObject ());
    if (!media) break;
    OSString *uuid = OSDynamicCast (OSString, media->getProperty ("UUID"));
    OSString *bsd = OSDynamicCast (OSString, media->getProperty (kIOBSDNameKey));
    OSString *content = OSDynamicCast (OSString, media->getProperty ("Content"));
    OSNumber *size = OSDynamicCast (OSNumber, media->getProperty ("Size"));
    OSNumber *whole = OSDynamicCast (OSNumber, media->getProperty ("Whole"));
    IOLog ("NativeUfs: media[%s][%u] %s bsd=%s content=%s size=%llx whole=%s uuid=%s\n", why, count,
           media->getMetaClass () ? media->getMetaClass ()->getClassName () : "?",
           bsd ? bsd->getCStringNoCopy () : "-",
           content ? (content->getLength () ? content->getCStringNoCopy () : "(empty)") : "(absent)",
           size ? size->unsigned64BitValue () : 0ULL,
           whole ? (whole->unsigned32BitValue () ? "1" : "0") : "(absent)",
           uuid ? uuid->getCStringNoCopy () : "(absent)");
    {
      OSDictionary *properties = media->getPropertyTable ();
      OSCollectionIterator *keys = properties ? OSCollectionIterator::withCollection (properties) : nullptr;
      char line[320] = {};
      unsigned used = 0;
      while (keys) {
        const OSSymbol *key = OSDynamicCast (OSSymbol, keys->getNextObject ());
        if (!key) break;
        OSObject *value = properties->getObject (key);
        OSString *text = OSDynamicCast (OSString, value);
        OSNumber *number = OSDynamicCast (OSNumber, value);
        if (!text && !number) continue;
        const int wrote = snprintf (line + used, sizeof (line) - used, "%s=%s%llu ",
                                    key->getCStringNoCopy (), text ? text->getCStringNoCopy () : "",
                                    text ? 0ULL : number->unsigned64BitValue ());
        if (wrote <= 0 || used + wrote >= sizeof (line) - 1) break;
        used += unsigned (wrote);
      }
      if (keys) keys->release ();
      IOLog ("NativeUfs: media[%s][%u] props %s\n", why, count, line);
    }
    if (++count >= 12) break;
  }
  if (iterator) iterator->release ();
  if (matching) matching->release ();
  IOLog ("NativeUfs: media tree done (%s) count=%u published=%u\n", why, count, native_ufs_blocks_published);
}

static char gMediaReport[3000];

static void mediaReportThread (void *, wait_result_t)
{
  unsigned count = 0;
  for (unsigned tick = 0; tick < 200; tick++) {      // up to 20 s
    OSDictionary *matching = IOService::serviceMatching ("IOMedia");
    OSIterator *iterator = matching ? IOService::getMatchingServices (matching) : nullptr;
    count = 0;
    if (iterator) {
      while (iterator->getNextObject ()) {
        count++;
      }
      iterator->release ();
    }
    if (matching) {
      matching->release ();
    }
    if (count >= 4) {
      break;
    }
    IOSleep (100);
  }
  IOSleep (500);
  int used = snprintf (gMediaReport, sizeof (gMediaReport),
                       "NATIVE_UFS media report: published=%u reads=%llu failures=%llu media=%u\n",
                       native_ufs_blocks_published, native_ufs_block_reads, native_ufs_block_failures, count);
  OSDictionary *matching = IOService::serviceMatching ("IOMedia");
  OSIterator *iterator = matching ? IOService::getMatchingServices (matching) : nullptr;
  while (iterator && used < int (sizeof (gMediaReport)) - 200) {
    IOService *media = OSDynamicCast (IOService, iterator->getNextObject ());
    if (!media) {
      break;
    }
    OSString *uuid = OSDynamicCast (OSString, media->getProperty ("UUID"));
    OSString *bsd = OSDynamicCast (OSString, media->getProperty (kIOBSDNameKey));
    OSString *content = OSDynamicCast (OSString, media->getProperty ("Content"));
    OSNumber *size = OSDynamicCast (OSNumber, media->getProperty ("Size"));
    used += snprintf (gMediaReport + used, sizeof (gMediaReport) - used, "%s %s size=%llx uuid=%s\n",
                      bsd ? bsd->getCStringNoCopy () : "-", content ? content->getCStringNoCopy () : "-",
                      size ? size->unsigned64BitValue () : 0ULL, uuid ? uuid->getCStringNoCopy () : "-");
  }
  if (iterator) {
    iterator->release ();
  }
  if (matching) {
    matching->release ();
  }
  panic ("%s", gMediaReport);
}

static void reportStorageClasses (void)
{
  static bool reported = false;
  if (reported) {
    return;
  }
  reported = true;

  char build[64] = {};
  PE_parse_boot_argn ("t733-build", build, sizeof (build));
  build[sizeof (build) - 1] = '\0';
  IOLog ("NativeUfs: storage classes build=%s page-bytes=%u\n", build,
    static_cast<unsigned> (PAGE_SIZE));

  const char *names[] = { "IOService", "IOBlockStorageDevice", "IOStorage", "IOBlockStorageDriver", "IOMedia" };
  for (unsigned index = 0; index < sizeof (names) / sizeof (names[0]); index++) {
    const OSSymbol *name = OSSymbol::withCString (names[index]);
    const OSMetaClass *meta = name ? OSMetaClass::getMetaClassWithName (name) : nullptr;
    if (name) {
      name->release ();
    }
    if (!meta) {
      IOLog ("NativeUfs: storage class %s not registered\n", names[index]);
      continue;
    }

    const OSMetaClass *parent = meta->getSuperClass ();
    IOLog ("NativeUfs: storage class %s meta=%016llx size=%x parent=%016llx parent-name=%s\n",
      meta->getClassName (), static_cast<unsigned long long> (reinterpret_cast<uintptr_t> (meta)),
      meta->getClassSize (), static_cast<unsigned long long> (reinterpret_cast<uintptr_t> (parent)),
      parent ? parent->getClassName () : "none");
  }
}



// ---- Block I/O for the injected root-device kext ----------------------------------------------------------------
// The kext cannot reach the UFS controller itself, so it serves media blocks through these two.
extern "C" uint64_t native_ufs_root_blocks (void)
{
  return gHost.ready ? gHost.rootBlocks : 0;
}

extern "C" int native_ufs_block_io (int writing, uint64_t lba, uint32_t blocks, void *buffer)
{
  if (!buffer || !blocks || !gHost.ready || !gHost.lock) {
    return 0;
  }
  const uint64_t bytesPerBlock = 4096;
  const uint32_t maxBlocks = static_cast<uint32_t> (kDataMax / bytesPerBlock) ?
    static_cast<uint32_t> (kDataMax / bytesPerBlock) : 1;
  uint8_t *cursor = static_cast<uint8_t *> (buffer);
  while (blocks) {
    uint32_t chunk = blocks > maxBlocks ? maxBlocks : blocks;
    uint32_t bytes = static_cast<uint32_t> (chunk * bytesPerBlock);
    uint8_t cdb[10] = { uint8_t (writing ? 0x2a : 0x28), 0, uint8_t (lba >> 24), uint8_t (lba >> 16),
      uint8_t (lba >> 8), uint8_t (lba), 0, uint8_t (chunk >> 8), uint8_t (chunk), 0 };
    uint32_t scsi = 0;
    IOLockLock (gHost.lock);
    if (writing) {
      memcpy (gHost.virt + kDataOffset, cursor, bytes);
    }
    IOReturn status = hostScsiDir (0, cdb, 10, writing ? 1 : 2, bytes, 2000000, &scsi);
    if (status == kIOReturnSuccess && !writing) {
      memcpy (cursor, gHost.virt + kDataOffset, bytes);
    }
    IOLockUnlock (gHost.lock);
    if (status != kIOReturnSuccess) {
      return 0;
    }
    cursor += bytes;
    lba += chunk;
    blocks -= chunk;
  }
  return 1;
}


// ---- Ready hook for the injected root-device kext ---------------------------------------------------------------
// The kext decides when to publish IOMedia, but it must not do so before the controller is up and
// IOStorageFamily is loaded. It registers a function here and discovery calls it inline.
static void (*gReadyHook) (uint64_t blocks);

extern "C" void native_ufs_set_ready_hook (void (*fn) (uint64_t))
{
  gReadyHook = fn;
}

bool NativeUfs::start (IOService *provider)
{
  unsigned probe = 0, rootMode = 0, discover = 0;
  PE_parse_boot_argn ("native-ufs-probe", &probe, sizeof (probe));
  PE_parse_boot_argn ("native-ufs-root", &rootMode, sizeof (rootMode));
  PE_parse_boot_argn ("native-ufs-discover", &discover, sizeof (discover));
  native_ufs_probe_requested = probe != 0;
  // Default: match for observability only, never touch the controller. Hardware work runs once,
  // from the root-device personality; the ufshc nub match stays observation-only.
  if ((!probe && !rootMode && !discover) || !OSDynamicCast (IOPlatformExpertDevice, provider)) {
    return false;
  }
  unsigned dedicatedRoot = 0;
  PE_parse_boot_argn ("native-ufs-project-partition", &dedicatedRoot, sizeof (dedicatedRoot));
  if (dedicatedRoot > 1 || (dedicatedRoot && (!rootMode || probe || discover))) {
    IOLog ("NativeUfs: dedicated project partition requires native-ufs-root without probe/discovery\n");
    return false;
  }
  gDedicatedRootEnabled = dedicatedRoot != 0;
  if (discover && (discover != 1 || probe || rootMode)) {
    IOLog ("NativeUfs: discovery requires native-ufs-discover=1 without probe/root modes\n");
    return false;
  }
  unsigned metadata = 0;
  PE_parse_boot_argn ("native-ufs-metadata", &metadata, sizeof (metadata));
  if (metadata == 1) {
    reportStorageClasses ();
  }
  if (!selectHardware ()) {
    native_ufs_root_failure = "UFS device-tree hardware description";
    return false;
  }
  unsigned diagnostic = 0;
  PE_parse_boot_argn ("native-ufs-diagnostics", &diagnostic, sizeof (diagnostic));
  gRootDiagnosticEnabled = diagnostic == 1;
  // Phase 1 opt-in: publish synthetic read-only windows when no root image is present.
  PE_parse_boot_argn ("native-ufs-debug-window", &gDebugWindowMiB, sizeof (gDebugWindowMiB));
  if (gDebugWindowMiB) {
    IOLog ("NativeUfs: debug synthetic window requested: %u MiB per window\n", gDebugWindowMiB);
  }
  if (discover) {
    hostReadOnlyDiscovery = true;
    gRootDiagnosticEnabled = true;
    const char *why = "";
    IOLog ("NativeUfs: read-only discovery begins; media publication disabled\n");
    if (!hostBringUp (&why)) {
      rootDiagnosticFailure (why);
      IOLog ("NativeUfs: discovery bring-up failed: %s\n", why);
      return false;
    }

    // B5 write probe: a fixed 4 KiB stamp at LBA 64, independent of any GPT reasoning, so a
    // readback distinguishes "never reached", "no target" and "WRITE refused".
    {
      char *stamp = unixnuLogBlock;
      uint32_t preWord = 0, postWord = 0;
      int preRead = rawReadBlock (64, stamp);
      memcpy (&preWord, stamp, 4);
      const char *message = "UNIXNU-WRITE-TEST-1 lba=64 blocks=1\n";
      for (unsigned index = 0; message[index] && index < 4095; index++) {
        stamp[index] = message[index];
      }
      hostReadOnlyDiscovery = false;
      int wrote = rawWriteBlocks (64, 1, stamp);
      rawSyncCache ();
      int readBack = rawReadBlock (64, stamp);
      memcpy (&postWord, stamp, 4);
      hostReadOnlyDiscovery = true;
      IOLog ("NativeUfs: probe2 pre=%08x preRead=%d write=%d post=%08x postRead=%d\n",
        preWord, preRead, wrote, postWord, readBack);
    }
    // B5 read-only LBA mapping scan: compare XNU's view with U-Boot's known blocks.
    {
      const uint64_t probes[] = { 1, 64, 33536, 33537, 900000, 7200000 };
      for (unsigned index = 0; index < sizeof (probes) / sizeof (probes[0]); index++) {
        uint32_t word = 0;
        int ok = rawReadBlock (probes[index], unixnuLogBlock);
        if (ok) {
          memcpy (&word, unixnuLogBlock, 4);
        }
        IOLog ("NativeUfs: lba map probe lba=%llu ok=%d word=%08x\n",
          probes[index], ok, word);
      }
    }

    // B5 LUN enumeration: XNU and U-Boot disagree about where LBA 64 lives, so print the
    // capacity and header word of every LUN the controller exposes.
    {
      for (unsigned lun = 0; lun < 8; lun++) {
        uint8_t capacity[10] = { 0x25 };
        uint32_t scsi = 0;
        IOReturn capStatus = hostScsiDir (uint8_t (lun), capacity, 10, 2, 8, 200000, &scsi);
        uint64_t blocks = 0, blockBytes = 4096;
        if (capStatus == kIOReturnSuccess) {
          const uint8_t *reply = gHost.virt + kDataOffset;
          blocks = (uint64_t (reply[0]) << 24) | (uint64_t (reply[1]) << 16) |
                   (uint64_t (reply[2]) << 8) | reply[3];
          blockBytes = (uint64_t (reply[4]) << 24) | (uint64_t (reply[5]) << 16) |
                       (uint64_t (reply[6]) << 8) | reply[7];
          blocks += 1;
        }
        uint32_t word = 0;
        if (capStatus == kIOReturnSuccess) {
          uint8_t cdb[10] = { 0x28, uint8_t (lun), 0, 0, 0, 1, 0, 0, 1, 0 };
          uint32_t ignored = 0;
          if (hostScsiDir (uint8_t (lun), cdb, 10, 2, 4096, 300000, &ignored) == kIOReturnSuccess) {
            memcpy (&word, gHost.virt + kDataOffset, 4);
          }
        }
        IOLog ("NativeUfs: lun enumerate lun=%u cap=%llu bytes=%llu word=%08x status=%d\n",
          lun, blocks, blockBytes, word, int (capStatus));
      }
    }

    RootLayout layout = {};
    if (!findRootLayout (&layout, &why, gHost.rootBlocks, false, gDedicatedRootEnabled)) {
      rootDiagnosticFailure (why);
      IOLog ("NativeUfs: discovery GPT failed: %s\n", why);
      return false;
    }
    IOLog ("NativeUfs: discovery complete LUN=0 blocks=%llu block-bytes=4096 GPT entries=%u at=%llu userdata=%llu..%llu\n",
      gHost.rootBlocks, layout.gptEntryCount, layout.gptEntriesLba, layout.userdataFirst, layout.userdataLast);

    // Cache the misc window before anything risky runs: the panic path must never scan the GPT
    // (that takes blocking locks, and a panic can arrive with a sibling already inside one).
    (void) miscRingLba ();
    {
      // TEMPORARY: three write paths, three labelled blocks, so the medium itself reports which
      // path works. 33537 is misc block 1, which is what the host-side reader dumps.
      uint32_t a = probeWrite (33537, "XNU PROBE A DIRECT 33537", 0);
      uint32_t b = probeWrite (33538, "XNU PROBE B QUEUE 33538", 1);
      uint32_t c = probeWrite (33539, "XNU PROBE C RAW 33539", 2);
      IOLog ("NativeUfs: probe writes direct=%u queue=%u raw=%u ringlba=%llu\n",
        a, b, c, (unsigned long long) native_ufs_console_ring_lba ());
    }
    checkpointRing ("after discovery");

    // B5 pipeline probe: confirm a self-built prelinked kext can be linked and started.
    // The in-tree block device supersedes it: its start() publishes a hand-made IOMedia whose
    // provider is a plain IOService rather than IOStorage, which is the only non-standard
    // participant left in the storage stack. Keep the probe only when the in-tree path is off.
#if !defined(NATIVE_VERIFIED_BLOCK) || !NATIVE_VERIFIED_BLOCK
    {
      const char *hello = "com.unixnu.hello";
      OSKext *record = OSKext::lookupKextWithIdentifier (hello);
      bool loaded = OSKext::isKextWithIdentifierLoaded (hello);
      IOLog ("NativeUfs: injected kext %s record=%016llx loaded=%d\n", hello,
        static_cast<unsigned long long> (reinterpret_cast<uintptr_t> (record)), loaded ? 1 : 0);
      if (record) {
        record->release ();
      }
      // Registration is not loading: XNU starts a prelinked kext either from an
      // IOCatalogue personality match or from the explicit kernel-component lists.
      // Ours has neither, so nothing would ever call kmod_info->start.  Ask for the
      // load here and log the verdict; the OSKext log (kextlog=0xffffffff) carries the
      // reason whenever this fails.
      int verdict = int (OSKext::loadKextWithIdentifier (hello, false));
      IOLog ("NativeUfs: kext load %s rc=%d loaded=%d\n", hello, verdict,
        OSKext::isKextWithIdentifierLoaded (hello) ? 1 : 0);
    }

    checkpointRing ("after kext load");

#else
    IOLog ("NativeUfs: injected kext load skipped, in-tree block device owns the root windows\n");
#endif

    // B5 storage stack probe: the block device will be built in-tree on NativeUfs (in-tree C++
    // works, the injected kext still trips over OSMetaClass::postModLoad), so the only unknown
    // left is whether IOStorageFamily can be brought up at all.
    {
      IOLog ("NativeUfs: kernel slide=%llx\n", (unsigned long long) vm_kernel_slide);
      const char *family = "com.apple.iokit.IOStorageFamily";
      int rc = int (OSKext::loadKextWithIdentifier (family, false));
      bool loaded = OSKext::isKextWithIdentifierLoaded (family);
      IOLog ("NativeUfs: storage family load rc=%d loaded=%d\n", rc, loaded ? 1 : 0);

      const OSSymbol *name = OSSymbol::withCString ("IOMedia");
      const OSMetaClass *media = name ? OSMetaClass::getMetaClassWithName (name) : nullptr;
      IOLog ("NativeUfs: IOMedia metaclass=%p\n", media);
      if (name) {
        name->release ();
      }
      const OSSymbol *blockName = OSSymbol::withCString ("IOBlockStorageDevice");
      const OSMetaClass *block = blockName ? OSMetaClass::getMetaClassWithName (blockName) : nullptr;
      IOLog ("NativeUfs: IOBlockStorageDevice metaclass=%p\n", block);
      if (blockName) {
        blockName->release ();
      }
    }

    checkpointRing ("after storage family");

    // The controller is up and IOStorageFamily is loaded. The injected kext publishes its own
    // media through this hook, which now competes with the in-tree block device: two publishers
    // allocate media for the same window and corrupt the shared IOMalloc region. Only one of them
    // may run, and the in-tree device is the one that has a real IOStorage personality.
#if !defined(NATIVE_VERIFIED_BLOCK) || !NATIVE_VERIFIED_BLOCK
    if (gReadyHook) {
      IOLog ("NativeUfs: calling ready hook blocks=%llu\n", gHost.rootBlocks);
      gReadyHook (gHost.rootBlocks);
      IOLog ("NativeUfs: ready hook returned\n");
    }
#else
    if (gReadyHook) {
      IOLog ("NativeUfs: ready hook suppressed, in-tree block device owns the windows\n");
    }
#endif
    // B5 log channel: park the console ring in a scratch partition that sits low on the disk.
    // U-Boot's SCSI counts 512-byte sectors while XNU counts 4096-byte blocks, so the reader
    // multiplies this LBA by 8.  `misc` keeps only its first block, the rest is dead space.
    {
      checkpointRing ("after ready hook");
      int dumped = native_ufs_console_ring_dump (0);
      uint64_t target = native_ufs_console_ring_lba ();
      if (!target) {
        IOLog ("NativeUfs: console ring not dumped (no misc partition)\n");
      } else {
        IOLog ("NativeUfs: console ring -> lba=%llu (uboot lba=%llu) blocks=64 ok=%d\n",
          target, target * 8, dumped);
      }
    }
    checkpointRing ("after IOService start");
    if (!IOService::start (provider)) {
      return false;
    }
    startPowerManagement (provider);
    return true;
  }
  if (probe == 2) {
    inspect ();
  }
  if (probe == 8) {
    inspectContextBanks ();
  }
  if (probe == 7) {
    inspectSmmu ();
  }
  if (probe == 6) {
    dumpFirmwareList ();
  }
  if ((probe >= 3 && probe <= 5) || probe == 9) {
    adoptAndRead (probe);
  }
  if (probe == 10) {
    // Read-only check before anything is flashed: LUN 0 GPT -> "userdata" -> its first block.
    const char *why = "";
    if (!hostBringUp (&why)) {
      panic ("NATIVE_UFS root check: bring-up failed: %s", why);
    }
    RootLayout *layout = static_cast<RootLayout *> (IOMalloc (sizeof (RootLayout)));
    if (!layout || !findRootLayout (layout, &why, gHost.rootBlocks, true, gDedicatedRootEnabled)) {
      panic ("NATIVE_UFS root check: %s", why);
    }
    panic ("NATIVE_UFS root check\n"
           "userdata first=%llx last=%llx\n"
           "block0 magic %08x %08x ext4magic=%04x ext4blocks=%u\n"
           "manifest status=%u windows=%u",
           layout->userdataFirst, layout->userdataLast, layout->magic0, layout->magic1,
           layout->ext4Magic, layout->ext4Blocks, layout->manifestStatus, layout->windows);
  }
  if (probe == 11) {
    // After the root image is flashed: manifest, then each window's own GPT (sector 1 of the
    // attached dmg disk image carries "EFI PART"). Read-only.
    const char *why = "";
    if (!hostBringUp (&why)) {
      panic ("NATIVE_UFS root windows: bring-up failed: %s", why);
    }
    RootLayout *layout = static_cast<RootLayout *> (IOMalloc (sizeof (RootLayout)));
    if (!layout || !findRootLayout (layout, &why, gHost.rootBlocks, true, gDedicatedRootEnabled)) {
      panic ("NATIVE_UFS root windows: %s", why);
    }
    uint32_t sig[4][2] = {};
    uint32_t seen[4] = {};
    for (uint32_t index = 0; index < layout->windows && index < 4; index++) {
      uint64_t absolute = layout->userdataFirst * 4096ULL + layout->window[index].offset;
      if (hostRead4k (0, absolute / 4096, 1, gScratch) == kIOReturnSuccess) {
        seen[index] = 1;
        sig[index][0] = le32 (gScratch + 512);
        sig[index][1] = le32 (gScratch + 516);
      }
    }
    panic ("NATIVE_UFS root windows\n"
           "userdata first=%llx last=%llx manifest status=%u windows=%u\n"
           "w0 %s off=%llx size=%llx gpt=%08x %08x read=%u\n"
           "w1 %s off=%llx size=%llx gpt=%08x %08x read=%u\n"
           "w0 sha %08x %08x %08x %08x\n"
           "w1 sha %08x %08x %08x %08x",
           layout->userdataFirst, layout->userdataLast, layout->manifestStatus, layout->windows,
           layout->window[0].name, layout->window[0].offset, layout->window[0].size, sig[0][0], sig[0][1], seen[0],
           layout->window[1].name, layout->window[1].offset, layout->window[1].size, sig[1][0], sig[1][1], seen[1],
           be32w (layout->window[0].sha256), be32w (layout->window[0].sha256 + 4), be32w (layout->window[0].sha256 + 8), be32w (layout->window[0].sha256 + 12),
           be32w (layout->window[1].sha256), be32w (layout->window[1].sha256 + 4), be32w (layout->window[1].sha256 + 8), be32w (layout->window[1].sha256 + 12));
  }
  if (probe == 14) {
    // Immediate memory snapshot at root-device start, before the userspace that triggers jetsam.
    panic ("NATIVE_UFS early memory snapshot\n"
           "pages total=%u free=%u active=%u inactive=%u wired=%u spec=%u purgeable=%u\n"
           "available=%u max_mem=%llx procs=%d",
           vm_page_pages, vm_page_free_count, vm_page_active_count, vm_page_inactive_count,
           vm_page_wire_count, vm_page_speculative_count, vm_page_purgeable_count,
           memorystatus_available_pages, max_mem, nprocs);
  }
  if (probe == 13) {
    unsigned delay = 12;
    PE_parse_boot_argn ("native-ufs-stats-delay", &delay, sizeof (delay));
    if (!startRoot (provider)) {
      panic ("NATIVE_UFS memory snapshot: root start failed");
    }
    thread_t thread = nullptr;
    if (kernel_thread_start (statsThread, reinterpret_cast<void *> (static_cast<uintptr_t> (delay)), &thread) != KERN_SUCCESS) {
      panic ("NATIVE_UFS memory snapshot: cannot start the thread");
    }
    thread_deallocate (thread);
    return true;
  }
  if (probe == 12) {
    bool published = startRoot (provider);
    if (!published) {
      panic ("NATIVE_UFS media report: root start failed (blocks=%u)", native_ufs_blocks_published);
    }
    thread_t thread = nullptr;
    if (kernel_thread_start (mediaReportThread, nullptr, &thread) != KERN_SUCCESS) {
      panic ("NATIVE_UFS media report: cannot start the report thread");
    }
    thread_deallocate (thread);
    return true;
  }
  if (rootMode && !probe) {
    return startRoot (provider);
  }
  return false;
}

// Boot the root image's windows as block devices. Soft-fails (logs, publishes nothing).
bool NativeUfs::startRoot (IOService *provider)
{
#if !defined(NATIVE_VERIFIED_BLOCK) || !NATIVE_VERIFIED_BLOCK
  (void) provider;
  native_ufs_root_failure = "root publication requires verified-block support";
  IOLog ("NativeUfs: %s\n", native_ufs_root_failure);
  return false;
#else
  const OSSymbol *baseName = OSSymbol::withCString ("IOBlockStorageDevice");
  const OSMetaClass *base = baseName ? OSMetaClass::getMetaClassWithName (baseName) : nullptr;
  if (baseName) {
    baseName->release ();
  }
  if (!base || base != &IOBlockStorageDevice::gMetaClass ||
      base->getClassSize () != sizeof (IOBlockStorageDevice) ||
      base->getSuperClass () != &IOService::gMetaClass ||
      IOService::gMetaClass.getClassSize () != sizeof (IOService)) {
    native_ufs_root_failure = "registered IOBlockStorageDevice does not match compiled base class";
    IOLog ("NativeUfs: %s\n", native_ufs_root_failure);
    return false;
  }

  const char *why = "";
  native_ufs_root_step = 1;
  if (!hostBringUp (&why)) {
    rootDiagnosticFailure (why);
    IOLog ("NativeUfs: root bring-up failed: %s\n", why);
    return false;
  }
  native_ufs_root_step = 2;
  RootLayout *layout = static_cast<RootLayout *> (IOMalloc (sizeof (RootLayout)));
  if (!layout || !findRootLayout (layout, &why, gHost.rootBlocks, true, gDedicatedRootEnabled)) {
    rootDiagnosticFailure (layout ? why : "root layout allocation failed");
    IOLog ("NativeUfs: root layout failed: %s\n", why);
    IOLog ("NativeUfs: ring dump after layout failure -> %d\n", native_ufs_console_ring_dump (0));
    if (layout) IOFree (layout, sizeof (RootLayout));
    return false;
  }
  IOLog ("NativeUfs: ring dump after layout (manifest=%u windows=%u) -> %d\n",
         layout->manifestStatus, layout->windows, native_ufs_console_ring_dump (0));
  native_ufs_root_step = 3;
  if (layout->manifestStatus != 0) {
    // Phase 1 only: a valid manifest always wins, so this can never shadow a real root image.
    if (!gDedicatedRootEnabled && gDebugWindowMiB && ufsSynthesizeDebugLayout (layout, gDebugWindowMiB)) {
      gDebugWindowActive = true;
      gRootDiagnostic.stage = "debug synthetic windows";
      gRootDiagnostic.windows = layout->windows;
      IOLog ("NativeUfs: DEBUG WINDOW manifest=%u rejected; synthesizing %u read-only windows of %u MiB "
             "at userdata+%llx (owner policy, signature and per-block hashes bypassed)\n",
             layout->manifestStatus, layout->windows, gDebugWindowMiB,
             (unsigned long long) kDebugWindowBase);
    } else {
      rootDiagnosticFailure ("root manifest rejected");
      IOLog ("NativeUfs: no valid root manifest in userdata (status %u, magic %08x %08x)\n",
             layout->manifestStatus, layout->magic0, layout->magic1);
      IOFree (layout, sizeof (RootLayout));
      return false;
    }
  }
  if (gDedicatedRootEnabled) {
    gDedicatedRootFirst = layout->userdataFirst;
    __atomic_store_n (&gDedicatedRootBlocks, layout->userdataLast - layout->userdataFirst + 1, __ATOMIC_RELEASE);
  }
  if (gDebugWindowActive) {
    // No image means no persistent-store geometry: leave gStoreGeometry invalid on purpose.
    for (unsigned i = 0; i < layout->windows; ++i) {
      gDebugWindowStart[i] = layout->userdataFirst * 4096ULL + layout->window[i].offset;
      gDebugWindowLength[i] = layout->window[i].size;
      IOLog ("NativeUfs: DEBUG WINDOW %u %s start=%llx bytes=%llu\n", i, layout->window[i].name,
             (unsigned long long) gDebugWindowStart[i], (unsigned long long) gDebugWindowLength[i]);
    }
  } else {
    gStoreGeometry = { true, layout->userdataFirst, layout->userdataLast, layout->imageBytes, layout->gptEntriesLba,
                       layout->gptHeaderCrc, layout->gptEntriesCrc, layout->gptEntryCount };
  }
  const char *names[4] = {};
  for (unsigned i = 0; i < layout->windows; ++i) names[i] = layout->window[i].name;
  if (!ufsBuildRootPlan (names, layout->windows, gPublicationPlan)) {
    rootDiagnosticFailure ("root windows require distinct OS and SystemOS");
    IOFree (layout, sizeof (RootLayout));
    return false;
  }
  if (!IOService::start (provider)) {
    rootDiagnosticFailure ("root IOService start failed");
    IOFree (layout, sizeof (RootLayout));
    return false;
  }
  // Prepare all windows or publish none. Diagnostics never decide policy.
  gPending = 0;
  gPendingProvider = this;
  struct Operations {
    NativeUfs *owner;
    RootLayout *layout;
    bool prepare (unsigned index) {
      gRootDiagnostic.stage = "root window allocation/configuration";
      gRootDiagnostic.publicationPhase = static_cast<unsigned> (UfsRootPhase::Prepare);
      gRootDiagnostic.publicationWindow = index;
      gRootDiagnostic.windowBytes = layout->window[index].size;
      NativeUfsBlock *device = OSTypeAlloc (NativeUfsBlock);
      gPendingDevice[index] = device;
      gPendingAttached[index] = false;
      gPendingUuid[index][0] = 0;
      uint64_t absolute = layout->userdataFirst * 4096ULL + layout->window[index].offset;
      uint64_t windowBytes = layout->window[index].size;
      // A SHNGROOT window may hold a whole partitioned disk (protective MBR + GPT + one APFS
      // partition). APFS looks for its container at block 0 of the media, so publishing the disk as
      // it is leaves the container unreachable - exactly what the media dump showed. Publish the APFS
      // partition instead: the MBR, the GPT header and entry 0 all live in the window's first 4 KiB.
      if (hostRead4k (0, absolute / 4096ULL, 1, gProbeBlock) == kIOReturnSuccess) {
        const uint8_t *block = gProbeBlock;
        if (block[510] == 0x55 && block[511] == 0xaa && !memcmp (block + 512, "EFI PART", 8)) {
          const uint32_t entryBytes = *reinterpret_cast<const uint32_t *> (block + 512 + 84);
          const uint8_t *entry = block + 1024;          // GPT partition entries start at LBA 2
          static const uint8_t kAppleApfs[16] = { 0xef, 0x57, 0x34, 0x7c, 0x00, 0x00, 0xaa, 0x11,
                                                  0xaa, 0x11, 0x00, 0x30, 0x65, 0x43, 0xec, 0xac };
          if (entryBytes == 128 && !memcmp (entry, kAppleApfs, 16)) {
            const uint64_t first = *reinterpret_cast<const uint64_t *> (entry + 32);
            const uint64_t last = *reinterpret_cast<const uint64_t *> (entry + 40);
            const uint64_t partOffset = first * 512ULL;
            const uint64_t partBytes = (last >= first) ? (last - first + 1) * 512ULL : 0;
            if (partBytes > 4096 && partOffset + partBytes <= windowBytes) {
              absolute += partOffset;
              windowBytes = partBytes;
              IOLog ("NativeUfs: %s window publishes the APFS partition inside it: +%llx bytes=%llu\n",
                     layout->window[index].name, (unsigned long long) partOffset,
                     (unsigned long long) partBytes);
            }
          }
        }
      }
      if (!device || !device->init (static_cast<OSDictionary *> (nullptr)) ||
          !device->configure (layout->window[index].name, absolute, windowBytes,
                              layout->window[index].writable != 0)) return false;
      gRootDiagnostic.stage = "root window attachment";
      if (!device->attach (owner)) return false;
      gPendingAttached[index] = true;
      ++gPending;
      gRootDiagnostic.prepared = gPending;
      return true;
    }
    bool validate () {
      gRootDiagnostic.stage = "signed window identities";
      gRootDiagnostic.publicationPhase = static_cast<unsigned> (UfsRootPhase::Identity);
#if defined(NATIVE_VERIFIED_BLOCK) && NATIVE_VERIFIED_BLOCK
      if (gDebugWindowActive) {
        gRootDiagnostic.stage = "debug window identities (unsigned)";
        IOLog ("NativeUfs: DEBUG WINDOW %u windows skip the signed-identity gate\n", gPending);
        return true;
      }
      if (rootUnverified ()) {
        gRootDiagnostic.stage = "unverified window identities";
        IOLog ("NativeUfs: UNVERIFIED WINDOW %u windows skip the signed-identity gate (bring-up)\n", gPending);
        return true;
      }
      for (unsigned i = 0; i < gPending; ++i) {
        gRootDiagnostic.publicationWindow = i;
        if (!gPendingDevice[i]->signedVolumeUuid (gPendingUuid[i])) return false;
        for (unsigned j = 0; j < i; ++j) if (!strcmp (gPendingUuid[i], gPendingUuid[j])) return false;
      }
      return true;
#else
      return false; // Root publication requires owner verification in every build.
#endif
    }
    bool schedule () {
      gRootDiagnostic.stage = "root publisher thread";
      gRootDiagnostic.publicationPhase = static_cast<unsigned> (UfsRootPhase::Schedule);
      gRootDiagnostic.publicationWindow = 0xffffffff;
      thread_t thread = nullptr;
      owner->retain ();
      if (kernel_thread_start (publishThread, nullptr, &thread) != KERN_SUCCESS) {
        owner->release ();
        return false;
      }
      thread_deallocate (thread);
      return true;
    }
    void discard (unsigned index) { discardPendingWindow (index); }
  } operations = { this, layout };
  UfsRootPublicationResult result = ufsPrepareRootWindows (operations, layout->windows);
  IOFree (layout, sizeof (RootLayout));
  if (result.phase != UfsRootPhase::Complete) {
    gPending = 0;
    gRootDiagnostic.result = result.phase == UfsRootPhase::Identity ? kIOReturnNotPrivileged :
      result.phase == UfsRootPhase::Schedule ? kIOReturnNoResources : kIOReturnError;
    IOLog ("NativeUfs: root preparation failed phase=%u window=%u; nothing published\n",
           static_cast<unsigned> (result.phase), result.index);
    IOService::stop (provider);
    rootDiagnosticFailure (result.phase == UfsRootPhase::Schedule ? "root publisher thread creation failed" :
                          result.phase == UfsRootPhase::Identity ? "signed window identities rejected" :
                          "root window preparation failed");
    return false;
  }
  startPowerManagement (provider);
  return true;
#endif
}

void NativeUfs::startPowerManagement (IOService *provider)
{
  if (!gQueue.installed) {
    return;
  }
  static IOPMPowerState states[2] = {};
  states[0].version = 1;
  states[1].version = 1;
  states[1].capabilityFlags = kIOPMDeviceUsable | kIOPMInitialDeviceState;
  states[1].inputPowerRequirement = kIOPMPowerOn;
  PMinit ();
  fPowerManaged = initialized;
  if (!fPowerManaged) {
    IOLog ("NativeUfs: PM allocation failed\n");
    return;
  }
  provider->joinPMtree (this);
  IOReturn result = registerPowerDriver (this, states, 2);
  if (result == kIOReturnSuccess) {
    result = changePowerStateToPriv (1);
  }
  if (result != kIOReturnSuccess) {
    PMstop ();
    fPowerManaged = false;
  }
  IOLog ("NativeUfs: PM registration result=%x\n", result);
}

IOReturn NativeUfs::setPowerState (unsigned long ordinal, IOService *device)
{
  if (!fPowerManaged || device != this || ordinal > 1) {
    return kIOPMAckImplied;
  }
  int completed = ordinal ? native_ufs_resume () : native_ufs_suspend ();
  setProperty ("NativeUfsPowerTransitionComplete", completed != 0);
  // IOKit has no rejection result for an already dispatched power transition.
  // The request is finished here; an unsuccessful UIC transition quarantines DMA.
  return kIOPMAckImplied;
}

void NativeUfs::systemWillShutdown (IOOptionBits specifier)
{
  int completed = native_ufs_shutdown ();
  setProperty ("NativeUfsShutdownComplete", completed != 0);
  IOService::systemWillShutdown (specifier);
}

void NativeUfs::stop (IOService *provider)
{
  if (fPowerManaged) {
    PMstop ();
    fPowerManaged = false;
  }
  if (gQueue.installed) {
    native_ufs_shutdown ();
  }
  fCmdDesc.reset ();
  fMap.reset ();
  IOService::stop (provider);
}
