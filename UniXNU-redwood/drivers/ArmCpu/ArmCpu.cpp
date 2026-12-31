// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOCPU.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSymbol.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>

// Exact private entry from Darwin 23 arm/rtclock.h. Its full data header is
// not exported to IOKit; the IRQ path calls the real kernel implementation.
extern "C" void rtclock_intr (unsigned int);
extern "C" void ast_on (int cpu, unsigned int reasons);
static const unsigned int kAstPreempt = 0x01U;   // AST_PREEMPT (osfmk/kern/ast.h)
// Kernel-internal entries used for secondary CPU startup (Darwin 23 osfmk).
extern "C" vm_offset_t ml_static_vtop (vm_offset_t);
extern "C" char LowResetVectorBase[], LowResetVectorEnd[], ResetHandlerData[], const_boot_args[];
extern "C" char sysreg_restore[], cpu_ttep[];
extern "C" kern_return_t processor_start (processor_t);
extern "C" void processor_wait_for_start (processor_t);
extern "C" kern_return_t kernel_thread_start (void (*) (void *, wait_result_t), void *, thread_t *);
extern "C" void thread_deallocate (thread_t);
extern "C" thread_t current_thread (void);
extern "C" uint64_t thread_tid (thread_t);
extern "C" kern_return_t thread_terminate (thread_t);

extern "C" {
volatile uint32_t armcpu_registered = 0;
volatile uint32_t armcpu_gic_ready = 0;
volatile uint64_t armcpu_timer_interrupts = 0;
volatile uint32_t armcpu_timer_selftest = 0;   // 1: count + force AST instead of rtclock_intr
volatile uint64_t armcpu_ipi_interrupts = 0;
volatile uint64_t armcpu_ipi_sent = 0;       // SGIs the kernel asked ArmCpu::signalCPU to send
volatile uint64_t armcpu_ipi_selftest_sent = 0;
// Boot core's own GIC registers read back once after enabling (own frame, the same one just written): 0 IGROUPR0, 1 ISENABLER0, 2 GICD_CTLR,
// 3 GICD_TYPER, 4 IGRPMODR0, 5 ICC_PMR_EL1, 6 ICC_IGRPEN1_EL1, 7 ICC_SRE_EL1.
volatile uint32_t armcpu_gic_boot[8];
volatile uint32_t armcpu_core_timer[8], armcpu_core_sgi[8];   // per logical core: architectural timer interrupts and SGI 0 taken
volatile uint32_t armcpu_core_ipi_sent[8][8]; // Indexed by the sending and receiving logical CPU numbers.
volatile uint32_t armcpu_core_gic[8][8]; // Redistributor offset, group, enabled, WAKER, SRE, CTLR, PMR, IGRPEN1.
volatile uint32_t armcpu_core_timer_samples[8], armcpu_core_timer_expired[8];
volatile uint64_t armcpu_core_timer_ticks[8], armcpu_core_timer_ctl[8];
volatile int32_t armcpu_core_timer_tval[8];
volatile uint32_t armcpu_core_pending[8], armcpu_core_active[8];
volatile uint32_t armcpu_ipi_first_pending[8][8]; // Target pending bits after the first send for each CPU pair.
volatile uint64_t armcpu_ipi_first_sgi[8][8]; // Affinity operand constructed for the first send for each CPU pair.
volatile uint32_t armcpu_secondary_entry[8] __attribute__((aligned(64))); // Reset entry: 1 CPU data found, 2 entering common_start, 3 reached arm_init_cpu.
volatile uint32_t armcpu_scheduler_online[8]; // processor_wait_for_start observed the CPU leave startup state.
static bool gSpiIpi = false;                // boot-arg armcpu-spi-ipi=1: IPIs are software-pended SPIs 1008+core routed to that core (ICC_SGI1R_EL1 generates nothing on this board)
static bool gSelfIpi = false;               // boot-arg armcpu-self-ipi=1: every core sends itself SGI 0 from initCPU
static bool gRedistributorIpi = false;      // armcpu-redist-ipi=1 writes SGI0 pending on the target redistributor.
volatile uint32_t armcpu_irq_phase = 0,armcpu_irq_id = 1023;
// UNIXNU bring-up: per-core PC sample taken in the timer IRQ. elr_el1/spsr_el1 at entry name the
// interrupted instruction and the exception level it ran at (0 = EL0 userland, 4/5 = EL1 kernel),
// so a thread that spins instead of waiting can be placed without reading any other thread's stack.
// `armcpu_sample_same` counts consecutive identical samples, i.e. how long the core has been looping.
volatile uint64_t armcpu_sample_pc[8], armcpu_sample_same[8];
volatile uint32_t armcpu_sample_el[8], armcpu_sample_tid[8];
volatile uint32_t armcpu_quiesce_calls = 0,armcpu_halt_calls = 0;
// Secondary-CPU bring-up evidence (sheng-smp=1). Step values: 1 nub started, 2 registered, 3 start thread running,
// 4 PSCI CPU_ON issued, 5 entered initCPU on the new core, 6 GIC redistributor ready, 7 interrupt interface ready, 8 scheduler startup finished.
volatile uint32_t armcpu_smp_requested = 0, armcpu_smp_running = 0, armcpu_smp_conduit = 0;
volatile uint32_t armcpu_smp_step[8], armcpu_smp_mpidr[8], armcpu_smp_seen_mpidr[8], armcpu_smp_fail[8], armcpu_boot_mpidr = 0;
// System registers seen on each secondary core at initCPU entry: CurrentEL, SCTLR_EL1, TCR_EL1, MAIR_EL1 (low words), MIDR_EL1.
volatile uint32_t armcpu_smp_sys[8][5], armcpu_boot_sys[5];
volatile int32_t armcpu_smp_psci_rc[8];
}

#define ARMCPU_SMP_SLOTS 8

class ArmCpu : public IOCPU {
  OSDeclareDefaultStructors (ArmCpu)
  OSSharedPtr<IOMemoryMap> distributor;
  OSSharedPtr<IOMemoryMap> redistributors;
  IOCPUInterruptController *controller = nullptr;
  const OSSymbol *cpuName = nullptr;
  uintptr_t dist = 0;
  uintptr_t redist = 0;
  uint64_t affinity = 0;
  uintptr_t redistBase = 0;
  uint64_t redistSize = 0;
  bool skipGic = false;
  bool diagnosePower = false;
  bool secondary = false;
  uint32_t logicalId = 0;
  bool mapGic (void);
  bool initDistributor (void);
  bool wakeRedistributor (bool local);
  bool finishSecondary (void);
  static void drainPending (void);
  bool prepareGic (void);
  void startSecondary (void);
  static void startThread (void *argument, wait_result_t);
  void enableGic (void);
  void interrupt (void);
  static void dispatch (void *target, void *, void *, int);
public:
  IOService *probe (IOService *provider, SInt32 *score) override;
  bool start (IOService *provider) override;
  void initCPU (bool boot) override;
  void quiesceCPU (void) override;
  void haltCPU (void) override;
  kern_return_t startCPU (vm_offset_t, vm_offset_t) override;
  void signalCPU (IOCPU *target) override;
  void pendIpi (void);
  uint64_t signalTarget (void) const { return affinity; }
  void enableCPUTimeBase (bool enabled) override;
  void lateBringUp (bool timer);   // console-driven interrupt bring-up (XNU never calls initCPU here)
  void timerSelfTest (uint32_t tval);   // G0: arm PPI 27 and force AST preemption
  void lateGicStep (unsigned step);   // one group of enableGic() writes, for bisection
  const OSSymbol *getCPUName (void) override;
};

OSDefineMetaClassAndStructors (ArmCpu, IOCPU)

// Redistributor ISENABLER0 enables the scheduler's SGI 0 and virtual timer PPI 27.
static const uint32_t kSgiPpiEnable = 1U | (1U << 27);
// 10 ms tick on the 19.2 MHz virtual counter.
static const uint64_t kTimerTickTval = 192000ULL;

static const uint32_t kIpiSpiBase = 1008;   // INTIDs 1008..1015 stand for 'IPI to logical core 0..7'

static uint32_t read32 (uintptr_t base, unsigned offset)
{
  return *reinterpret_cast<volatile uint32_t *>(base + offset);
}

static void write32 (uintptr_t base, unsigned offset, uint32_t value)
{
  *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}

// Distributor side of the software IPI of logical core `core`: group 1, edge-triggered, priority 0x80, routed to affinity `aff`, enabled.
static void spiIpiConfigure (uintptr_t dist, uint32_t core, uint64_t aff)
{
  const uint32_t id = kIpiSpiBase + core;
  write32 (dist, 0x80 + (id / 32) * 4, read32 (dist, 0x80 + (id / 32) * 4) | (1U << (id % 32)));
  write32 (dist, 0xc00 + (id / 16) * 4, read32 (dist, 0xc00 + (id / 16) * 4) | (2U << ((id % 16) * 2)));
  write32 (dist, 0x400 + (id / 4) * 4, 0x80808080);
  *reinterpret_cast<volatile uint64_t *>(dist + 0x6000 + 8ULL * id) = aff & 0xff00ffffffULL;
  __asm__ volatile ("dsb sy" ::: "memory");
  write32 (dist, 0x100 + (id / 32) * 4, 1U << (id % 32));
  __asm__ volatile ("dsb sy" ::: "memory");
}

static void spiIpiSend (uintptr_t dist, uint32_t core)
{
  const uint32_t id = kIpiSpiBase + core;
  __asm__ volatile ("dsb ishst" ::: "memory");
  write32 (dist, 0x200 + (id / 32) * 4, 1U << (id % 32));
  __asm__ volatile ("dsb sy" ::: "memory");
}

static uint64_t counter (void)
{
  uint64_t value;
  __asm__ volatile ("isb\n\tmrs %0, cntvct_el0" : "=r" (value) :: "memory");
  return value;
}

static bool waitClear (uintptr_t base, unsigned offset, uint32_t mask)
{
  uint64_t frequency;
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (frequency));
  uint64_t started = counter ();
  while ((read32 (base, offset) & mask) != 0) {
    if (counter () - started > frequency / 10) {
      return false;
    }
  }
  return true;
}

// GIC state shared by all CPU nubs. The boot CPU maps the distributor and redistributor frames; a secondary core
// only needs the virtual addresses and its own redistributor frame.
static OSSharedPtr<IOMemoryMap> gDistMap, gRedistMap;
static uintptr_t gDist = 0, gFrames = 0;
static uint64_t gFramesSize = 0;
static IOCPUInterruptController *gController = nullptr;
static volatile uint32_t gGicShared = 0;
static uint64_t gRedistStride = 0; // DT redistributor-stride; 0 = infer from GICR_TYPER.VLPIS
volatile uint32_t armcpu_gic_stride = 0, armcpu_gic_typer_probe[2];
static bool gSmpWanted = false;
// Secondary nubs never wait for the boot CPU (IOSleep needs the timer that only the boot nub enables): they queue here and
// the boot nub, or a late secondary once the boot CPU is registered, finishes them.
static class ArmCpu *volatile gPending[ARMCPU_SMP_SLOTS];

// HAL IPI routing: osfmk/arm64/machine_routines.c calls armcpu_hal_signal() with the
// target core's DT affinity when the platform has no ACC block; this table maps that
// affinity back to the CPU nub that owns the target redistributor.
static class ArmCpu *gHalCpu[ARMCPU_SMP_SLOTS];
static volatile uint32_t gBootRegistered = 0;
static bool gRemoteGic = false; // sheng-smp-gic=1: the boot CPU prepares a new core's redistributor before CPU_ON

// Shared peripheral interrupts (GICv3 SPIs, INTID 32..1019). A driver attaches a handler for one INTID; the line is set to
// Group 1 non-secure, priority 0xa0, the given trigger and routed to the boot CPU (GICD_IROUTER, affinity routing is on),
// then enabled. The handler runs in the primary interrupt context, before the EOI, and must clear a level source.
// An SPI without a handler is counted and disabled instead of being acknowledged forever.
#define ARMCPU_SPI_SLOTS 16
struct ArmCpuSpi {uint32_t id; void (*handler) (void *); void *context; volatile uint64_t count;};
static ArmCpuSpi gSpi[ARMCPU_SPI_SLOTS];
static volatile uint32_t gSpiUsed = 0;
static IOLock *gSpiRegistrationLock = nullptr;
static uint64_t gBootAffinity = 0;
extern "C" {
volatile uint64_t armcpu_spi_unhandled = 0;
volatile uint32_t armcpu_spi_unhandled_id = 0;
}
extern "C" {
volatile uint64_t armcpu_ipi_unmatched = 0;
volatile uint64_t armcpu_ipi_unmatched_mpidr = 0;
volatile uint64_t armcpu_ipi_first_affinity[ARMCPU_SMP_SLOTS] = {0};
volatile uint64_t armcpu_ipi_pended = 0;
volatile uint64_t armcpu_ipi_pended_cpu[ARMCPU_SMP_SLOTS] = {0};
}

IOService *ArmCpu::probe (IOService *provider, SInt32 *score)
{
  OSData *type = OSDynamicCast (OSData, provider->getProperty ("device_type"));
  OSData *reg = OSDynamicCast (OSData, provider->getProperty ("reg"));
  uint32_t id;
  if ((type == nullptr) || (type->getLength () != 4) ||
      (memcmp (type->getBytesNoCopy (), "cpu", 4) != 0) ||
      (reg == nullptr) || (reg->getLength () < sizeof (id))) {
    return nullptr;
  }
  memcpy (&id, reg->getBytesNoCopy (), sizeof (id));
  const int cpu = ml_get_cpu_number (id);
  if (cpu < 0 || cpu >= ARMCPU_SMP_SLOTS) {
    return nullptr;
  }
  if (cpu != ml_get_boot_cpu_number ()) {
    unsigned smp = 0;
    PE_parse_boot_argn ("sheng-smp", &smp, sizeof (smp));
    if (smp == 0) {
      return nullptr; // Secondary startup is opt-in (sheng-smp=1).
    }
  }
  return IOCPU::probe (provider, score);
}

bool ArmCpu::mapGic (void)
{
  IORegistryEntry *soc = IORegistryEntry::fromPath ("/arm-io", gIODTPlane);
  // devicetree.py exports every hardware node as /arm-io/<unixnu,adt-name>; this board names
  // the GIC "interrupt-controller" (dts/board.dts), and only older trees called it "intc".
  IORegistryEntry *gic = IORegistryEntry::fromPath ("/arm-io/interrupt-controller", gIODTPlane);
  const bool fellBack = (gic == nullptr);
  if (fellBack) {
    gic = IORegistryEntry::fromPath ("/arm-io/intc", gIODTPlane);
  }
  IOLog ("ArmCpu: mapGic lookup soc=%p gic=%p node=%s\n", (void *) soc, (void *) gic,
         (gic == nullptr) ? "none" : (fellBack ? "intc" : "interrupt-controller"));
  if ((soc == nullptr) || (gic == nullptr)) {
    if (soc != nullptr) { soc->release (); }
    if (gic != nullptr) { gic->release (); }
    return false;
  }
  OSData *ranges = OSDynamicCast (OSData, soc->getProperty ("ranges"));
  OSData *reg = OSDynamicCast (OSData, gic->getProperty ("reg"));
  OSData *compatible = OSDynamicCast (OSData, gic->getProperty ("compatible"));
  IOLog ("ArmCpu: mapGic props ranges=%u reg=%u compatible=%u\n",
         (unsigned) (ranges ? ranges->getLength () : 0), (unsigned) (reg ? reg->getLength () : 0),
         (unsigned) (compatible ? compatible->getLength () : 0));
  uint64_t bus[3] = {};
  uint64_t regions[4] = {};
  bool valid = (ranges != nullptr) && (ranges->getLength () == sizeof (bus)) &&
               (reg != nullptr) && (reg->getLength () == sizeof (regions)) &&
               (compatible != nullptr) && (compatible->getLength () == 11) &&
               (memcmp (compatible->getBytesNoCopy (), "arm,gic-v3", 11) == 0);
  if (valid) {
    memcpy (bus, ranges->getBytesNoCopy (), sizeof (bus));
    memcpy (regions, reg->getBytesNoCopy (), sizeof (regions));
  }
  IOLog ("ArmCpu: mapGic valid=%d base=%08x window=%08x dist=%08x+%08x redist=%08x+%08x\n",
         int (valid), (unsigned) bus[1], (unsigned) bus[2], (unsigned) regions[0],
         (unsigned) regions[1], (unsigned) regions[2], (unsigned) regions[3]);
  OSData *strideProperty = OSDynamicCast (OSData, gic->getProperty ("redistributor-stride"));
  if (strideProperty != nullptr && strideProperty->getLength () == sizeof (uint64_t)) {
    memcpy (&gRedistStride, strideProperty->getBytesNoCopy (), sizeof (uint64_t));
    if (gRedistStride != 0x20000 && gRedistStride != 0x30000 && gRedistStride != 0x40000) { gRedistStride = 0; }
  }
  armcpu_gic_stride = static_cast<uint32_t> (gRedistStride);
  soc->release ();
  gic->release ();
  if (!valid || (regions[1] < 0x10000) || (regions[3] < 0x20000)) {
    IOLog ("ArmCpu: mapGic rejected valid=%d distSize=%08x redistSize=%08x\n", int (valid),
           (unsigned) regions[1], (unsigned) regions[3]);
    return false;
  }
  for (unsigned index = 0; index < 4; index += 2) {
    if ((regions[index] < bus[0]) || (regions[index] - bus[0] > bus[2]) ||
        (regions[index + 1] > bus[2] - (regions[index] - bus[0])) ||
        (bus[1] + regions[index] - bus[0] < bus[1])) {
      IOLog ("ArmCpu: mapGic region %u (%08x+%08x) outside the arm-io window\n", index,
             (unsigned) regions[index], (unsigned) regions[index + 1]);
      return false;
    }
  }
  OSSharedPtr<IOMemoryDescriptor> distMemory (IOMemoryDescriptor::withPhysicalAddress (
      bus[1] + regions[0] - bus[0], regions[1], kIODirectionInOut), OSNoRetain);
  OSSharedPtr<IOMemoryDescriptor> rdMemory (IOMemoryDescriptor::withPhysicalAddress (
      bus[1] + regions[2] - bus[0], regions[3], kIODirectionInOut), OSNoRetain);
  if (!distMemory || !rdMemory) {
    return false;
  }
  distributor = OSSharedPtr<IOMemoryMap> (distMemory->map (kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
  redistributors = OSSharedPtr<IOMemoryMap> (rdMemory->map (kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
  if (!distributor || !redistributors) {
    IOLog ("ArmCpu: mapGic mapping failed dist=%p redist=%p\n", (void *) distributor.get (),
           (void *) redistributors.get ());
    return false;
  }
  dist = static_cast<uintptr_t> (distributor->getVirtualAddress ());
  if (((read32 (dist, 0xffe8) >> 4) & 15) != 3) {
    IOLog ("ArmCpu: mapGic pidr2=%08x architecture=%u not GICv3\n", read32 (dist, 0xffe8),
           (read32 (dist, 0xffe8) >> 4) & 15);
    return false;
  }
  IOLog ("ArmCpu: mapGic ok dist=%p pidr2=%08x\n", (void *) dist, read32 (dist, 0xffe8));
  redistBase = static_cast<uintptr_t> (redistributors->getVirtualAddress ());
  redistSize = regions[3];
  gDistMap = distributor;
  gRedistMap = redistributors;
  gDist = dist;
  gFrames = redistBase;
  gFramesSize = redistSize;
  return true;
}

bool ArmCpu::initDistributor (void)
{
  uint32_t ctl = read32 (dist, 0);
  write32 (dist, 0, ctl & ~3U);
  if (!waitClear (dist, 0, 1U << 31)) { return false; }
  write32 (dist, 0, (ctl & ~3U) | 16U);
  if (!waitClear (dist, 0, 1U << 31)) { return false; }
  unsigned interrupts = ((read32 (dist, 4) & 31) + 1) * 32;
  for (unsigned id = 32; id < interrupts && id < 1020; id += 32) {
    write32 (dist, 0x180 + id / 8, 0xffffffff);
  }
  return true;
}

// Runs on the core whose redistributor is configured: the frame is selected by that core's own MPIDR affinity.
bool ArmCpu::wakeRedistributor (bool local)
{
  uintptr_t frames = redistBase;
  // local: this core finds its own frame from MPIDR. Remote: the boot CPU prepares a not-yet-started core's frame
  // from the DT affinity, so the new core never needs GIC MMIO of its own.
  if (local) { __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (affinity)); }
  uint32_t target = static_cast<uint32_t> ((affinity & 0xffffff) | ((affinity >> 8) & 0xff000000));
  redist = 0;
  for (uint64_t offset = 0; offset + 0x20000 <= redistSize;) {
    armcpu_gic_typer_probe[0] = static_cast<uint32_t> (offset);
    uint64_t typer = *reinterpret_cast<volatile uint64_t *> (frames + offset + 8);
    armcpu_gic_typer_probe[1] = static_cast<uint32_t> (typer);
    if (static_cast<uint32_t> (typer >> 32) == target) {
      redist = frames + offset;
      break;
    }
    if ((typer & 16) != 0) { break; }
    offset += gRedistStride != 0 ? gRedistStride : ((typer & 2) != 0 ? 0x40000 : 0x20000);
  }
  if (redist == 0) { return false; }
  write32 (redist, 0x14, read32 (redist, 0x14) & ~2U);
  if (!waitClear (redist, 0x14, 4)) { return false; }
  uintptr_t sgi = redist + 0x10000;
  write32 (sgi, 0x180, 0xffffffff);
  if (!waitClear (redist, 0, 8)) {
    return false;
  }
  write32 (sgi, 0x80, 0xffffffff);
  write32 (sgi, 0xd00, 0);
  write32 (sgi, 0x280, 0xffffffff);
  write32 (sgi, 0xc04, read32 (sgi, 0xc04) & ~(2U << ((27 - 16) * 2)));
  for (unsigned offset = 0x400; offset < 0x420; offset += 4) {
    write32 (sgi, offset, 0x80808080);
  }
  if (!local) { write32 (sgi, 0x100, kSgiPpiEnable); }
  __asm__ volatile ("dsb sy" ::: "memory");
  return waitClear (redist, 0, 8);
}

bool ArmCpu::prepareGic (void)
{
  /* Step-by-step trace: armcpu_gic_ready stays 0 in the current boot, and every SPI registration
   * returns kIOReturnNotReady. Either this function is never reached, or one of its steps fails -
   * these prints say which, and PIDR2 says whether the distributor is really GICv3. */
  IOLog ("ArmCpu: prepareGic enter\n");
  gSpiRegistrationLock = IOLockAlloc ();
  if (gSpiRegistrationLock == nullptr) {
    IOLog ("ArmCpu: prepareGic lock failed\n");
    return false;
  }
  const bool mapped = mapGic ();
  IOLog ("ArmCpu: prepareGic map=%d\n", int (mapped));
  if (!mapped) {
    return false;
  }
  if (gDist != 0) {
    IOLog ("ArmCpu: prepareGic pidr2=%08x ctlr=%08x typer=%08x\n",
           read32 (gDist, 0xffe8), read32 (gDist, 0), read32 (gDist, 4));
  }
  const bool inited = initDistributor ();
  IOLog ("ArmCpu: prepareGic distributor=%d ctlr=%08x\n", int (inited),
         gDist != 0 ? read32 (gDist, 0) : 0U);
  if (!inited) {
    return false;
  }
  const bool woken = wakeRedistributor (true);
  IOLog ("ArmCpu: prepareGic redistributor=%d\n", int (woken));
  if (!woken) {
    return false;
  }
  gGicShared = 1;
  return true;
}

void ArmCpu::enableGic (void)
{
  uint64_t value;
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
  value |= 1;
  __asm__ volatile ("msr icc_sre_el1, %0\n\tisb" :: "r" (value) : "memory");
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
  if ((value & 1) == 0) { panic ("ArmCpu: GICv3 system register interface unavailable"); }
  __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (value));
  value &= ~2ULL; // EOImode 0: EOIR also deactivates the interrupt.
  __asm__ volatile ("msr icc_ctlr_el1, %0" :: "r" (value) : "memory");
  value = 0xff;
  __asm__ volatile ("msr icc_pmr_el1, %0" :: "r" (value) : "memory");
  value = 0;
  __asm__ volatile ("msr icc_bpr1_el1, %0" :: "r" (value) : "memory");
  if (!secondary) { gBootAffinity = affinity & 0xff00ffffffULL; }
  if (!secondary || !gRemoteGic) {
    write32 (redist + 0x10000, 0x100, kSgiPpiEnable);
  }
  if (!secondary) {
    write32 (dist, 0, read32 (dist, 0) | 0x12U);
  }
  value = 1;
  __asm__ volatile ("msr icc_igrpen1_el1, %0\n\tdsb sy\n\tisb" :: "r" (value) : "memory");
  armcpu_core_gic[logicalId][0] = static_cast<uint32_t> (redist - redistBase);
  armcpu_core_gic[logicalId][1] = read32 (redist + 0x10000, 0x80);
  armcpu_core_gic[logicalId][2] = read32 (redist + 0x10000, 0x100);
  armcpu_core_gic[logicalId][3] = read32 (redist, 0x14);
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
  armcpu_core_gic[logicalId][4] = static_cast<uint32_t> (value);
  __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (value));
  armcpu_core_gic[logicalId][5] = static_cast<uint32_t> (value);
  __asm__ volatile ("mrs %0, icc_pmr_el1" : "=r" (value));
  armcpu_core_gic[logicalId][6] = static_cast<uint32_t> (value);
  __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (value));
  armcpu_core_gic[logicalId][7] = static_cast<uint32_t> (value);
  if (!secondary) {
    uint64_t pmr, ig, sre;
    __asm__ volatile ("mrs %0, icc_pmr_el1" : "=r" (pmr));
    __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (ig));
    __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (sre));
    armcpu_gic_boot[0] = read32 (redist + 0x10000, 0x80);
    armcpu_gic_boot[1] = read32 (redist + 0x10000, 0x100);
    armcpu_gic_boot[2] = read32 (dist, 0);
    armcpu_gic_boot[3] = read32 (dist, 4);
    armcpu_gic_boot[4] = read32 (redist + 0x10000, 0xd00);
    armcpu_gic_boot[5] = static_cast<uint32_t> (pmr);
    armcpu_gic_boot[6] = static_cast<uint32_t> (ig);
    armcpu_gic_boot[7] = static_cast<uint32_t> (sre);
  }
  armcpu_gic_ready = 1;
  IOLog ("ArmCpu: enableGic ok cpu=%u dist=%p redist=%p ready=%u\n", logicalId,
         (void *) dist, (void *) redist, (unsigned) armcpu_gic_ready);
}


bool ArmCpu::start (IOService *provider)
{
  unsigned skip = 0;
  PE_parse_boot_argn ("armcpu-skip-gic", &skip, sizeof (skip));
  skipGic = skip != 0;
  unsigned selfIpi = 0;
  PE_parse_boot_argn ("armcpu-self-ipi", &selfIpi, sizeof (selfIpi));
  gSelfIpi = selfIpi == 1;
  unsigned spiIpi = 0;
  PE_parse_boot_argn ("armcpu-spi-ipi", &spiIpi, sizeof (spiIpi));
  gSpiIpi = spiIpi == 1;
  unsigned redistributorIpi = 0;
  PE_parse_boot_argn ("armcpu-redist-ipi", &redistributorIpi, sizeof (redistributorIpi));
  gRedistributorIpi = redistributorIpi == 1;
  if (gRedistributorIpi && gSpiIpi) {
    panic ("ArmCpu: select only one MMIO IPI method");
  }
  unsigned diagnostic = 0;
  PE_parse_boot_argn("armcpu-diagnostics", &diagnostic, sizeof(diagnostic));
  diagnosePower=diagnostic==1;
  uint32_t physical;
  OSData *reg = OSDynamicCast (OSData, provider->getProperty ("reg"));
  memcpy (&physical, reg->getBytesNoCopy (), sizeof (physical));
  logicalId = static_cast<uint32_t> (ml_get_cpu_number (physical));
  if (logicalId < ARMCPU_SMP_SLOTS) {
    __atomic_store_n (&gHalCpu[logicalId], this, __ATOMIC_RELEASE);
  }
  secondary = logicalId != static_cast<uint32_t> (ml_get_boot_cpu_number ());
  if (secondary) {
    if (!IOCPU::start (provider)) { return false; }
    armcpu_smp_step[logicalId] = 1;
    affinity = physical;
    armcpu_smp_mpidr[logicalId] = physical;
    cpuName = OSSymbol::withCStringNoCopy ("ARM architectural secondary CPU");
    if (cpuName == nullptr) { return false; }
    retain ();
    __atomic_store_n (&gPending[logicalId], this, __ATOMIC_RELEASE);
    if (__atomic_load_n (&gBootRegistered, __ATOMIC_ACQUIRE) != 0) {
      drainPending ();
    }
    return true;
  } else {
    uint64_t bootMpidr;
    __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (bootMpidr));
    armcpu_boot_mpidr = static_cast<uint32_t> (bootMpidr);
    armcpu_smp_mpidr[logicalId] = physical;
    armcpu_smp_seen_mpidr[logicalId] = static_cast<uint32_t> (bootMpidr);
    if ((!skipGic && !prepareGic ()) || !IOCPU::start (provider)) { return false; }
  {
    unsigned selftest = 0;
    PE_parse_boot_argn ("native-timer-selftest", &selftest, sizeof (selftest));
    if (selftest && !secondary) {
      /* The CPU interface has to be on before arming, otherwise group 1 is never delivered
       * (round 1 armed the timer with IGRPEN1=0 and nothing happened). */
      lateBringUp (false);
      timerSelfTest (192000);   // 10 ms at 19.2 MHz
    }
  }
  }
  cpuName = OSSymbol::withCStringNoCopy ("ARM architectural boot CPU");
  if (cpuName == nullptr) { return false; }
  ml_processor_info_t info = {};
  info.cpu_id = this;
  info.phys_id = physical;
  info.log_id = logicalId;
  info.cluster_id = static_cast<uint32_t> (ml_get_cluster_number (physical));
  info.cluster_type = ml_get_topology_info ()->cpus[logicalId].cluster_type;
  perfmon_interrupt_handler_func pmi = nullptr;
  kern_return_t status = ml_processor_register (&info, &machProcessor, &ipi_handler, &pmi);
  if (status != KERN_SUCCESS) { panic ("ArmCpu: CPU %u registration failed: %d", logicalId, status); }
  IOLog ("ArmCpu: CPU %u scheduler cluster=%u type=%u\n", logicalId, info.cluster_id, info.cluster_type);
  setCPUNumber (info.log_id);
  armcpu_registered = 1;
  unsigned smp = 0;
  PE_parse_boot_argn ("sheng-smp", &smp, sizeof (smp));
  gSmpWanted = smp != 0;
  unsigned remote = 0;
  PE_parse_boot_argn ("sheng-smp-gic", &remote, sizeof (remote));
  gRemoteGic = remote != 0;
  armcpu_smp_requested = gSmpWanted ? 1 : 0;
  unsigned cpuCount = static_cast<unsigned> (ml_get_max_cpu_number ()) + 1;
  controller = new IOCPUInterruptController;
  if ((controller == nullptr) || (controller->initCPUInterruptController (cpuCount, 1) != kIOReturnSuccess)) {
    panic ("ArmCpu: CPU interrupt controller allocation failed");
  }
  controller->registerCPUInterruptController ();
  controller->enableCPUInterrupt (this);
  if (controller->registerInterrupt (provider, logicalId, this, &ArmCpu::dispatch, nullptr) != kIOReturnSuccess) {
    panic ("ArmCpu: CPU IRQ action registration failed");
  }
  gController = controller;
  initCPU (true);
  armcpu_smp_step[logicalId] = 8;
  armcpu_scheduler_online[logicalId] = 1;
  IOLog ("ArmCpu: boot CPU %u affinity=%llx topology=%u SGI=0 timer=PPI27\n",
         logicalId, affinity, cpuCount);
  registerService ();
  __atomic_store_n (&gBootRegistered, 1U, __ATOMIC_RELEASE);
  drainPending ();
  return true;
}

void ArmCpu::drainPending (void)
{
  for (unsigned id = 1; id < ARMCPU_SMP_SLOTS; id++) {
    ArmCpu *cpu = __atomic_exchange_n (&gPending[id], static_cast<ArmCpu *> (nullptr), __ATOMIC_ACQ_REL);
    if (cpu != nullptr) { cpu->finishSecondary (); }
  }
}

bool ArmCpu::finishSecondary (void)
{
  dist = gDist;
  redistBase = gFrames;
  redistSize = gFramesSize;
  if (gRemoteGic && !wakeRedistributor (false)) {
    armcpu_smp_fail[logicalId] = 3;
    IOLog ("ArmCpu: CPU %u remote redistributor setup failed\n", logicalId);
    return false;
  }
  ml_processor_info_t info = {};
  info.cpu_id = this;
  info.phys_id = static_cast<uint32_t> (affinity);
  info.log_id = logicalId;
  info.cluster_id = static_cast<uint32_t> (ml_get_cluster_number (static_cast<uint32_t> (affinity)));
  info.cluster_type = ml_get_topology_info ()->cpus[logicalId].cluster_type;
  perfmon_interrupt_handler_func pmi = nullptr;
  kern_return_t status = ml_processor_register (&info, &machProcessor, &ipi_handler, &pmi);
  if (status != KERN_SUCCESS) {
    armcpu_smp_fail[logicalId] = 4;
    IOLog ("ArmCpu: CPU %u registration failed status=%d\n", logicalId, status);
    return false;
  }
  IOLog ("ArmCpu: CPU %u scheduler cluster=%u type=%u\n", logicalId, info.cluster_id, info.cluster_type);
  setCPUNumber (info.log_id);
  armcpu_smp_step[logicalId] = 2;
  setCPUState (kIOCPUStateUninitalized);
  registerService ();
  startSecondary ();
  return true;
}

// PSCI conduit comes from the /psci node of the device tree ("smc" or "hvc"); no default is assumed.
static bool psciConduit (bool *hvc)
{
  IORegistryEntry *psci = IORegistryEntry::fromPath ("/psci", gIODTPlane);
  if (psci == nullptr) { return false; }
  OSData *method = OSDynamicCast (OSData, psci->getProperty ("method"));
  bool ok = false;
  if (method != nullptr && method->getLength () == 4 && memcmp (method->getBytesNoCopy (), "smc", 4) == 0) {
    *hvc = false; ok = true;
  } else if (method != nullptr && method->getLength () == 4 && memcmp (method->getBytesNoCopy (), "hvc", 4) == 0) {
    *hvc = true; ok = true;
  }
  psci->release ();
  return ok;
}

static int64_t psciCall (bool hvc, uint64_t function, uint64_t a, uint64_t b, uint64_t c)
{
  register uint64_t x0 __asm__ ("x0") = function;
  register uint64_t x1 __asm__ ("x1") = a;
  register uint64_t x2 __asm__ ("x2") = b;
  register uint64_t x3 __asm__ ("x3") = c;
  if (hvc) {
    __asm__ volatile ("hvc #0" : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3) :: "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory", "cc");
  } else {
    __asm__ volatile ("smc #0" : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3) :: "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory", "cc");
  }
  return static_cast<int64_t> (x0);
}

void ArmCpu::startThread (void *argument, wait_result_t)
{
  ArmCpu *self = static_cast<ArmCpu *> (argument);
  armcpu_smp_step[self->logicalId] = 3;
  kern_return_t status = processor_start (self->machProcessor);
  if (status == KERN_SUCCESS) {
    processor_wait_for_start (self->machProcessor);
    __atomic_store_n (&armcpu_scheduler_online[self->logicalId], 1U, __ATOMIC_RELEASE);
    armcpu_smp_step[self->logicalId] = 8;
  } else {
    armcpu_smp_fail[self->logicalId] = 5;
  }
  IOLog ("ArmCpu: CPU %u scheduler startup status=%d entry=%u timer=%u ipi=%u\n",
         self->logicalId, status, armcpu_secondary_entry[self->logicalId],
         armcpu_core_timer[self->logicalId], armcpu_core_sgi[self->logicalId]);
  thread_terminate (current_thread ());
}

void ArmCpu::startSecondary (void)
{
  thread_t thread;
  if (kernel_thread_start (&ArmCpu::startThread, this, &thread) != KERN_SUCCESS) {
    armcpu_smp_psci_rc[logicalId] = -1000;
    IOLog ("ArmCpu: CPU %u startup thread allocation failed\n", logicalId);
    return;
  }
  thread_deallocate (thread);
}

void ArmCpu::initCPU (bool boot)
{
  IOLog ("ArmCpu: initCPU cpu=%u boot=%d secondary=%d\n", logicalId, int (boot), int (secondary));
  uint64_t registers[5];
  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (registers[0]));
  __asm__ volatile ("mrs %0, sctlr_el1" : "=r" (registers[1]));
  __asm__ volatile ("mrs %0, tcr_el1" : "=r" (registers[2]));
  __asm__ volatile ("mrs %0, mair_el1" : "=r" (registers[3]));
  __asm__ volatile ("mrs %0, midr_el1" : "=r" (registers[4]));
  for (unsigned index = 0; index < 5; index++) {
    armcpu_smp_sys[logicalId][index] = static_cast<uint32_t> (registers[index]);
  }

  if (secondary) {
    if (!boot) { panic ("ArmCpu: secondary resume is unsupported"); }
    armcpu_smp_step[logicalId] = 5;
    uint64_t mpidr;
    __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (mpidr));
    armcpu_smp_seen_mpidr[logicalId] = static_cast<uint32_t> (mpidr);
    if ((mpidr & 0xffff) != (affinity & 0xffff)) {
      armcpu_smp_fail[logicalId] = 1;
      panic ("ArmCpu: CPU %u affinity mismatch expected=%llx observed=%llx", logicalId, affinity, mpidr);
    }
    if (!gRemoteGic && !wakeRedistributor (true)) {
      armcpu_smp_fail[logicalId] = 2;
      panic ("ArmCpu: CPU %u redistributor initialization failed affinity=%llx", logicalId, mpidr);
    }
    armcpu_smp_step[logicalId] = 6;
    // The shared IOCPUInterruptController blocks registrations until every core is enabled, so the secondary cores
    // install their handler directly. ml_install_interrupt_handler() records it in the calling core's cpu_data.
    // 2026-11-12: this must happen BEFORE enableGic(): as soon as the CPU interface is enabled any pending PPI/IPI
    // is delivered, and sleh_irq calls the vector's handler unconditionally - a NULL slot is an instruction abort
    // at pc 0x0 (seen as "Kernel instruction fetch abort at pc 0x0, lr sleh_irq+0x44" right after CPU 4/5/6 start).
    ml_install_interrupt_handler (this, static_cast<int> (logicalId), this, reinterpret_cast<IOInterruptHandler> (&ArmCpu::dispatch), nullptr);
    enableGic ();
    if (gSpiIpi) { spiIpiConfigure (gDist, logicalId, affinity); }
    enableCPUTimeBase (true);
    setCPUState (kIOCPUStateRunning);
    armcpu_smp_step[logicalId] = 7;
    __atomic_fetch_add (&armcpu_smp_running, 1U, __ATOMIC_RELAXED);
    // XNU clears SIGPdisabled for a core the first time that core takes an IPI, and cpu_signal() silently skips a core until then; Apple's
    // CPU driver provokes it with a self-IPI from initCPU (osfmk/kern/machine.c, processor_up).
    signalCPU (this);
    return;
  }
  if (!boot) { panic ("ArmCpu: secondary/resume CPU startup is unsupported"); }
  if (skipGic) {
    // Explicit A/B hardware diagnostic: do not touch GIC MMIO or enable an
    // interrupt source. CPU registration still happens; the timer is left off.
    setCPUState (kIOCPUStateRunning);
    return;
  }
  enableGic ();
  if (gSpiIpi) { spiIpiConfigure (gDist, logicalId, affinity); }
  enableCPUTimeBase (true);
  setCPUState (kIOCPUStateRunning);
  if (gSmpWanted || gSelfIpi) {
    signalCPU (this);
  }
}

void ArmCpu::dispatch (void *target, void *, void *, int)
{
  static_cast<ArmCpu *> (target)->interrupt ();
}

void ArmCpu::interrupt (void)
{
  unsigned drained=0;
  for (;;) {
    armcpu_irq_phase=1;
    uint64_t id;
    __asm__ volatile ("mrs %0, icc_iar1_el1" : "=r" (id));
    armcpu_irq_id=static_cast<uint32_t>(id & 0xffffff);
    if ((id & 0xffffff) >= 1020) { armcpu_irq_phase=0;break; }
    if(diagnosePower && ++drained>128)panic("ArmCpu: IRQ drain exceeds 128 id=%llx timer=%llu IPI=%llu",id,armcpu_timer_interrupts,armcpu_ipi_interrupts);
    if ((id & 0xffffff) == 27) {
      __atomic_fetch_add (&armcpu_timer_interrupts, 1ULL, __ATOMIC_RELAXED);
      armcpu_core_timer[logicalId & 7] = armcpu_core_timer[logicalId & 7] + 1;
      {
        uint64_t elr, spsr;
        const unsigned slot = logicalId & 7;
        __asm__ volatile ("mrs %0, elr_el1" : "=r" (elr));
        __asm__ volatile ("mrs %0, spsr_el1" : "=r" (spsr));
        if (elr == armcpu_sample_pc[slot]) {
          armcpu_sample_same[slot] = armcpu_sample_same[slot] + 1;
        } else {
          armcpu_sample_same[slot] = 0;
        }
        armcpu_sample_pc[slot] = elr;
        armcpu_sample_el[slot] = static_cast<uint32_t> (spsr & 0xf);
        armcpu_sample_tid[slot] = static_cast<uint32_t> (thread_tid (current_thread ()));
      }
      if ((armcpu_core_timer[logicalId] & 1023U) == 1) {
        uint64_t control, value;
        __asm__ volatile ("mrs %0, cntv_ctl_el0" : "=r" (control));
        __asm__ volatile ("mrs %0, cntv_tval_el0" : "=r" (value));
        armcpu_core_timer_ctl[logicalId] = control;
        armcpu_core_timer_tval[logicalId] = static_cast<int32_t> (value);
        armcpu_core_timer_ticks[logicalId] = counter ();
        armcpu_core_timer_samples[logicalId] = armcpu_core_timer_samples[logicalId] + 1;
        if ((control & 4) != 0) {
          armcpu_core_timer_expired[logicalId] = armcpu_core_timer_expired[logicalId] + 1;
        }
        armcpu_core_pending[logicalId] = read32 (redist + 0x10000, 0x200);
        armcpu_core_active[logicalId] = read32 (redist + 0x10000, 0x300);
      }
      armcpu_irq_phase=2;
      /* CNTV is one-shot: re-arm before anything else. */
      {
        uint64_t tval = kTimerTickTval;
        __asm__ volatile ("msr cntv_tval_el0, %0" :: "r" (tval) : "memory");
      }
      if (armcpu_timer_selftest) {
        /* No rtclock_intr: XNU's timer state is not ready this early. Force an AST so the
         * scheduler can preempt the busy-polling thread and the console thread gets CPU. */
        ast_on (static_cast<int> (cpu_number ()), kAstPreempt);
      } else {
        rtclock_intr (0);
      }
      armcpu_irq_phase=3;
    } else if ((id & 0xffffff) == 0) {
      __atomic_fetch_add (&armcpu_ipi_interrupts, 1ULL, __ATOMIC_RELAXED);
      armcpu_core_sgi[logicalId & 7] = armcpu_core_sgi[logicalId & 7] + 1;
      armcpu_core_pending[logicalId] = read32 (redist + 0x10000, 0x200);
      armcpu_core_active[logicalId] = read32 (redist + 0x10000, 0x300);
      armcpu_irq_phase=4;
      if (ipi_handler != nullptr) { ipi_handler (); }
      armcpu_irq_phase=5;
    } else if (gSpiIpi && (id & 0xffffff) >= kIpiSpiBase && (id & 0xffffff) < kIpiSpiBase + 8) {
      __atomic_fetch_add (&armcpu_ipi_interrupts, 1ULL, __ATOMIC_RELAXED);
      armcpu_core_sgi[logicalId & 7] = armcpu_core_sgi[logicalId & 7] + 1;
      armcpu_irq_phase = 4;
      if (ipi_handler != nullptr) { ipi_handler (); }
      armcpu_irq_phase = 5;
    } else {
      const uint32_t intid = static_cast<uint32_t> (id & 0xffffff);
      ArmCpuSpi *spi = nullptr;
      const uint32_t used = __atomic_load_n (&gSpiUsed, __ATOMIC_ACQUIRE);
      for (uint32_t slot = 0; intid >= 32 && slot < used && spi == nullptr; slot++) {
        if (gSpi[slot].id == intid) { spi = &gSpi[slot]; }
      }
      if (spi != nullptr) {
        armcpu_irq_phase = 7;
        spi->count = spi->count + 1;
        spi->handler (spi->context);
      } else if (intid >= 32 && gDist != 0) {
        armcpu_spi_unhandled = armcpu_spi_unhandled + 1;
        armcpu_spi_unhandled_id = intid;
        write32 (gDist, 0x180 + (intid / 32) * 4, 1U << (intid % 32));
      } else {
        panic ("ArmCpu: unexpected architectural IRQ %llu", id);
      }
    }
    armcpu_irq_phase=6;
    __asm__ volatile ("msr icc_eoir1_el1, %0\n\tisb" :: "r" (id) : "memory");
  }
}

void ArmCpu::signalCPU (IOCPU *target)
{
  ArmCpu *peer = OSDynamicCast (ArmCpu, target);
  if (peer == nullptr || (peer->signalTarget () & 0xff) >= 16) {
    panic ("ArmCpu: unsupported CPU signal target");
  }
  uint64_t aff = peer->signalTarget ();
  uint64_t sgi = ((aff & 0xff00000000ULL) << 16) | ((aff & 0xff0000) << 16) |
                 ((aff & 0xff00) << 8) | (1ULL << (aff & 0xff));
  __atomic_fetch_add (&armcpu_ipi_sent, 1ULL, __ATOMIC_RELAXED);
  const uint32_t previous = __atomic_fetch_add (&armcpu_core_ipi_sent[logicalId][peer->logicalId], 1U, __ATOMIC_RELAXED);
  if (gSpiIpi) { spiIpiSend (gDist, peer->logicalId & 7); return; }
  if (gRedistributorIpi) {
    if (peer->redist == 0) {
      panic ("ArmCpu: CPU %u redistributor unavailable for IPI", peer->logicalId);
    }
    // GICv3 GICR_ISPENDR0 sets pending state for the target frame's non-secure SGI0.
    __asm__ volatile ("dsb ishst" ::: "memory");
    write32 (peer->redist + 0x10000, 0x200, 1U);
    __asm__ volatile ("dsb sy" ::: "memory");
  } else {
    __asm__ volatile ("dsb ishst\n\tmsr icc_sgi1r_el1, %0\n\tisb" :: "r" (sgi) : "memory");
  }
  if (previous == 0) {
    armcpu_ipi_first_sgi[logicalId][peer->logicalId] = sgi;
    armcpu_ipi_first_pending[logicalId][peer->logicalId] = read32 (peer->redist + 0x10000, 0x200);
  }
}

// Diagnostic: sends SGI 0 to the core whose MPIDR affinity is aff (the DT "reg" value, e.g. 0x100 for core 1) exactly as signalCPU
// does. The handler on the target runs the kernel's IPI callback with nothing pending, which is harmless. Returns nothing: the caller
// compares armcpu_ipi_interrupts before and after.
// Read-only snapshot of the GIC state that decides whether SGI 0 reaches the core with MPIDR affinity aff: its redistributor's SGI frame and
// the distributor control register. out: 0 IGROUPR0, 1 ISENABLER0, 2 ISPENDR0, 3 IGRPMODR0, 4 GICR_WAKER, 5 GICD_CTLR, 6 IPRIORITYR0, 7 found(1).
// armcpu_gic_diag_stage names the access in progress, so a read that never returns is identified from another thread:
// 0x100+frame walk, 2 IGROUPR0, 3 ISENABLER0, 4 ISPENDR0, 5 IGRPMODR0, 6 WAKER, 7 GICD_CTLR, 8 IPRIORITYR0, 9 done, 0xe not found.
volatile uint32_t armcpu_gic_diag_stage = 0;
extern "C" void armcpu_gic_diag (uint64_t aff, uint32_t *out)
{
  for (unsigned i = 0; i < 8; i++) { out[i] = 0xdeadbeef; }
  if (gDist == 0 || gFrames == 0) { armcpu_gic_diag_stage = 0xe; return; }
  const uint32_t target = static_cast<uint32_t> ((aff & 0xffffff) | ((aff >> 8) & 0xff000000));
  for (uint64_t offset = 0; offset + 0x20000 <= gFramesSize;) {
    armcpu_gic_diag_stage = 0x100 + static_cast<uint32_t> (offset >> 16);
    const uint64_t typer = *reinterpret_cast<volatile uint64_t *> (gFrames + offset + 8);
    if (static_cast<uint32_t> (typer >> 32) == target) {
      const uintptr_t redist = gFrames + offset, sgi = redist + 0x10000;
      armcpu_gic_diag_stage = 2; out[0] = read32 (sgi, 0x80);
      armcpu_gic_diag_stage = 3; out[1] = read32 (sgi, 0x100);
      armcpu_gic_diag_stage = 4; out[2] = read32 (sgi, 0x200);
      armcpu_gic_diag_stage = 5; out[3] = read32 (sgi, 0xd00);
      armcpu_gic_diag_stage = 6; out[4] = read32 (redist, 0x14);
      armcpu_gic_diag_stage = 7; out[5] = read32 (gDist, 0);
      armcpu_gic_diag_stage = 8; out[6] = read32 (sgi, 0x400);
      out[7] = 1;
      armcpu_gic_diag_stage = 9;
      return;
    }
    if ((typer & 16) != 0) { break; }
    offset += gRedistStride != 0 ? gRedistStride : ((typer & 2) != 0 ? 0x40000 : 0x20000);
  }
  armcpu_gic_diag_stage = 0xe;
}

// Does an SGI sent to the calling core itself become pending at its own CPU interface, and which INTIDs? Only system registers are used (no GIC
// MMIO). With IRQs masked, SGIs 0..15 are sent one at a time to this core's own MPIDR affinity through ICC_SGI1R_EL1 (Group 1) and, when that
// shows nothing, through ICC_SGI0R_EL1 (Group 0); ICC_HPPIR1_EL1 / ICC_HPPIR0_EL1 is polled and a pending SGI is acknowledged and ended here so the
// kernel never sees it. out[8], out[9]: CNTVCT ticks of one ICC_SGI1R_EL1 write and of one ICC_PMR_EL1 read (a trapped write costs far more). out: 0 MPIDR, 1 INTIDs pending as Group 1, 2 INTIDs pending as Group 0, 3 ICC_PMR, 4 ICC_IGRPEN1, 5 ICC_SRE, 6 ICC_CTLR, 7 ICC_RPR.
extern "C" void armcpu_sgi_selfprobe (uint64_t *out)
{
  uint64_t mpidr, daif, v;
  __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (mpidr));
  __asm__ volatile ("mrs %0, daif\n\tmsr daifset, #2\n\tisb" : "=r" (daif) :: "memory");
  for (unsigned i = 0; i < 10; i++) { out[i] = 0; }
  out[0] = mpidr;
  __asm__ volatile ("mrs %0, icc_pmr_el1" : "=r" (v)); out[3] = v;
  __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (v)); out[4] = v;
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (v)); out[5] = v;
  __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (v)); out[6] = v;
  __asm__ volatile ("mrs %0, icc_rpr_el1" : "=r" (v)); out[7] = v;
  if ((mpidr & 0xff) < 16) {
    const uint64_t base = ((mpidr & 0xff00000000ULL) << 16) | ((mpidr & 0xff0000) << 16) | ((mpidr & 0xff00) << 8) | (1ULL << (mpidr & 0xff));
    for (uint64_t intid = 0; intid < 16; intid++) {
      const uint64_t sgi = base | (intid << 24);
      uint64_t h = 1023, ta, tb;
      __asm__ volatile ("dsb ishst\n\tisb\n\tmrs %0, cntvct_el0\n\tisb" : "=r" (ta) :: "memory");
      __asm__ volatile ("msr icc_sgi1r_el1, %1\n\tisb\n\tmrs %0, cntvct_el0" : "=r" (tb) : "r" (sgi) : "memory");
      if (intid == 0) { out[8] = tb - ta; }
      for (unsigned polls = 0; polls < 400; polls++) {
        __asm__ volatile ("mrs %0, icc_hppir1_el1" : "=r" (h));
        if ((h & 0xffffff) == intid) { break; }
        __asm__ volatile ("isb" ::: "memory");
      }
      if ((h & 0xffffff) == intid) {
        out[1] |= 1ULL << intid;
        __asm__ volatile ("mrs %0, icc_iar1_el1" : "=r" (v));
        __asm__ volatile ("msr icc_eoir1_el1, %0\n\tisb" :: "r" (v) : "memory");
        continue;
      }
      __asm__ volatile ("dsb ishst\n\tmsr icc_sgi0r_el1, %0\n\tisb" :: "r" (sgi) : "memory");
      for (unsigned polls = 0; polls < 400; polls++) {
        __asm__ volatile ("mrs %0, icc_hppir0_el1" : "=r" (h));
        if ((h & 0xffffff) == intid) { break; }
        __asm__ volatile ("isb" ::: "memory");
      }
      if ((h & 0xffffff) == intid) {
        out[2] |= 1ULL << intid;
        __asm__ volatile ("mrs %0, icc_iar0_el1" : "=r" (v));
        __asm__ volatile ("msr icc_eoir0_el1, %0\n\tisb" :: "r" (v) : "memory");
      }
    }
  }
  {
    uint64_t ta, tb;
    ta = counter ();
    __asm__ volatile ("isb\n\tmrs %0, icc_pmr_el1\n\tisb" : "=r" (v) :: "memory");
    tb = counter ();
    out[9] = tb - ta;
  }
  __asm__ volatile ("msr daif, %0\n\tisb" :: "r" (daif) : "memory");
}

extern "C" void armcpu_ipi_selftest (uint64_t aff)
{
  uint64_t sgi = ((aff & 0xff00000000ULL) << 16) | ((aff & 0xff0000) << 16) | ((aff & 0xff00) << 8) | (1ULL << (aff & 0xff));
  armcpu_ipi_selftest_sent = armcpu_ipi_selftest_sent + 1;
  if (gSpiIpi) { spiIpiSend (gDist, static_cast<uint32_t> ((aff >> 8) & 7)); return; }
  __asm__ volatile ("dsb ishst\n\tmsr icc_sgi1r_el1, %0\n\tisb" :: "r" (sgi) : "memory");
}

// G0 step 2: arm the timer tick, log the read-only state before and after.
void ArmCpu::timerSelfTest (uint32_t tval)
{
  uint32_t isenabler = 0, igroupr = 0, isactiver = 0;
  if (redist != 0) {
    isenabler = read32 (redist + 0x10000, 0x100);
    igroupr = read32 (redist + 0x10000, 0x80);
    isactiver = read32 (redist + 0x10000, 0x300);
  }
  uint64_t ctl = 0, cur = 0, freq = 0, igrpen = 0;
  __asm__ volatile ("mrs %0, cntv_ctl_el0" : "=r" (ctl));
  __asm__ volatile ("mrs %0, cntv_tval_el0" : "=r" (cur));
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (freq));
  __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (igrpen));
  IOLog ("ArmCpu: timer before ctl=%llx tval=%llx frq=%llx isen=%08x group=%08x active=%08x igrpen1=%llx\n",
         ctl, cur, freq, isenabler, igroupr, isactiver, igrpen);
  armcpu_timer_selftest = 1;
  if (redist != 0) {
    write32 (redist + 0x10000, 0x100, isenabler | 3U | (1U << 27));
  }
  uint64_t value = tval;
  __asm__ volatile ("msr cntv_tval_el0, %0\n\tisb" :: "r" (value) : "memory");
  value = 1;
  __asm__ volatile ("msr cntv_ctl_el0, %0\n\tisb" :: "r" (value) : "memory");
  __asm__ volatile ("mrs %0, cntv_ctl_el0" : "=r" (ctl));
  __asm__ volatile ("mrs %0, cntv_tval_el0" : "=r" (cur));
  if (redist != 0) {
    isenabler = read32 (redist + 0x10000, 0x100);
  }
  IOLog ("ArmCpu: timer armed ctl=%llx tval=%llx isen=%08x\n", ctl, cur, isenabler);
}

void ArmCpu::lateBringUp (bool timer)
{
  if (dist == 0 || redist == 0) {
    IOLog ("ArmCpu: lateBringUp no mapping dist=%p redist=%p\n", (void *) dist, (void *) redist);
    return;
  }
  IOLog ("ArmCpu: lateBringUp enter cpu=%u timer=%d ready=%u\n", logicalId, int (timer),
         (unsigned) armcpu_gic_ready);
  {
    /* enableGic() assigns this and attachSpi() uses it for GICD_IROUTER; without it every SPI is
     * routed to affinity 0 and the interrupt is never delivered to this CPU. */
    uint64_t mpidr = 0;
    __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (mpidr));
    gBootAffinity = mpidr & 0xff00ffffffULL;
    IOLog ("ArmCpu: lateBringUp boot affinity=%llx (mpidr=%llx)\n", gBootAffinity, mpidr);
  }
  uint64_t value = 0;
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
  value |= 1;
  __asm__ volatile ("msr icc_sre_el1, %0\n\tisb" :: "r" (value) : "memory");
  __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
  IOLog ("ArmCpu: lateBringUp sre=%llx\n", value);
  __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (value));
  value &= ~2ULL;   // EOImode 0: EOIR also deactivates the interrupt.
  __asm__ volatile ("msr icc_ctlr_el1, %0" :: "r" (value) : "memory");
  value = 0xff;
  __asm__ volatile ("msr icc_pmr_el1, %0" :: "r" (value) : "memory");
  value = 0;
  __asm__ volatile ("msr icc_bpr1_el1, %0" :: "r" (value) : "memory");
  IOLog ("ArmCpu: lateBringUp ctlr/pmr/bpr1 done\n");
  /* XNU's IRQ entry needs a per-CPU interrupt handler; initCPU() would have installed it with
   * ml_install_interrupt_handler(), and initCPU() never runs on this port. Without this the first
   * delivered interrupt dies with "Kernel instruction fetch abort". */
  ml_install_interrupt_handler (this, static_cast<int> (logicalId), this,
                                reinterpret_cast<IOInterruptHandler> (&ArmCpu::dispatch), nullptr);
  IOLog ("ArmCpu: lateBringUp installed the per-CPU IRQ handler cpu=%u\n", logicalId);
  /* Group 1 for SGI0 and the timer PPI: with affinity routing the SGI/PPI group register lives in
   * the redistributor, and only ICC_IGRPEN1_EL1 is enabled, so a group-0 interrupt is dropped
   * silently. This was missing and is why nothing was ever delivered. */
  write32 (redist + 0x10000, 0x80, 3U | (1U << 27));
  write32 (redist + 0x10000, 0x100, 1U);
  write32 (dist, 0, read32 (dist, 0) | 0x12U);
  __asm__ volatile ("dsb sy" ::: "memory");
  IOLog ("ArmCpu: lateBringUp enables done isenabler0=%08x distctlr=%08x\n",
         read32 (redist + 0x10000, 0x100), read32 (dist, 0));
  if (timer) {
    /* PPI 27 + the architectural timer. enableCPUTimeBase() alone only sets CNTV_CTL: it never
     * programs TVAL and never enables the PPI, so no interrupt was ever forwarded. */
    IOLog ("ArmCpu: lateBringUp starting the timer PPI tval=%u\n", (unsigned) kTimerTickTval);
    write32 (redist + 0x10000, 0x100, 1U | (1U << 27));
    uint64_t tval = kTimerTickTval;
    __asm__ volatile ("msr cntv_tval_el0, %0\n\tisb" :: "r" (tval) : "memory");
    enableCPUTimeBase (true);
  }
  value = 1;
  __asm__ volatile ("msr icc_igrpen1_el1, %0\n\tdsb sy\n\tisb" :: "r" (value) : "memory");
  armcpu_gic_ready = 1;
  /* Nothing may print after this point: an interrupt can arrive immediately, and the handler must
   * not touch the console. `status` reports the result on the next command. */
}

void ArmCpu::enableCPUTimeBase (bool enabled)
{
  uint64_t value = enabled ? 1 : 2;
  __asm__ volatile ("msr cntv_ctl_el0, %0\n\tisb" :: "r" (value) : "memory");
}

void ArmCpu::quiesceCPU (void)
{
  armcpu_quiesce_calls=armcpu_quiesce_calls+1;
  if(diagnosePower)panic("ArmCpu: unsupported quiesce requested before timer/GIC disable caller=%p halt=%u timer=%llu phase=%u",__builtin_return_address(0),armcpu_halt_calls,armcpu_timer_interrupts,armcpu_irq_phase);
  enableCPUTimeBase (false);
  uint64_t value = 0;
  __asm__ volatile ("msr icc_igrpen1_el1, %0\n\tdsb sy\n\tisb" :: "r" (value) : "memory");
}

void ArmCpu::haltCPU (void)
{
  armcpu_halt_calls=armcpu_halt_calls+1;
  quiesceCPU ();
  setCPUState (kIOCPUStateStopped);
  __asm__ volatile ("msr daifset, #15" ::: "memory");
  for (;;) { __asm__ volatile ("wfi"); }
}

// The new core runs with its MMU and caches off until start_cpu enables them, so it reads the reset vector, ResetHandlerData
// and the boot arguments from memory. Write those lines back to the point of coherency first: on this SoC the boot CPU's
// dirty cache lines are not guaranteed to be visible to a core with caches off (XNU only flushes the per-CPU data).
static void cleanToMemory (const void *start, size_t length)
{
  uint64_t ctr;
  __asm__ volatile ("mrs %0, ctr_el0" : "=r" (ctr));
  uintptr_t line = static_cast<uintptr_t> (4) << ((ctr >> 16) & 15);
  uintptr_t address = reinterpret_cast<uintptr_t> (start) & ~(line - 1), end = reinterpret_cast<uintptr_t> (start) + length;
  for (; address < end; address += line) {
    __asm__ volatile ("dc cvac, %0" :: "r" (address) : "memory");
  }
  __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
}

kern_return_t ArmCpu::startCPU (vm_offset_t, vm_offset_t)
{
  if (!secondary) { return KERN_NOT_SUPPORTED; }
  bool hvc = false;
  if (!psciConduit (&hvc)) { armcpu_smp_psci_rc[logicalId] = -1001; return KERN_NOT_SUPPORTED; }
  armcpu_smp_conduit = hvc ? 2 : 1;
  // PSCI 0.2 CPU_ON (SMC64 function id); the entry point is the kernel's physical reset vector page, whose reset
  // code selects this core's cpu_data entry by MPIDR affinity. The context id is unused by that code.
  uint64_t entry = static_cast<uint64_t> (ml_static_vtop (reinterpret_cast<vm_offset_t> (LowResetVectorBase)));
  cleanToMemory (LowResetVectorBase, 0x10000);   // reset vector, start_cpu and the code up to the MMU enable
  cleanToMemory (ResetHandlerData, 0x1000);
  cleanToMemory (const_boot_args, 0x1000);
  cleanToMemory (sysreg_restore, 0x1000);
  cleanToMemory (cpu_ttep, sizeof (uint64_t));
  cleanToMemory (const_cast<const uint32_t *> (armcpu_secondary_entry), sizeof (armcpu_secondary_entry));
  armcpu_smp_step[logicalId] = 4;
  IOLog ("ArmCpu: CPU %u PSCI CPU_ON affinity=%llx entry=%llx conduit=%s\n",
         logicalId, affinity & 0xff00ffffffULL, entry, hvc ? "hvc" : "smc");
  int64_t result = psciCall (hvc, 0xc4000003ULL, affinity & 0xff00ffffffULL, entry, 0);
  armcpu_smp_psci_rc[logicalId] = static_cast<int32_t> (result);
  IOLog ("ArmCpu: CPU %u PSCI CPU_ON result=%lld\n", logicalId, result);
  if (result != 0) {
    panic ("ArmCpu: CPU %u PSCI CPU_ON failed result=%lld affinity=%llx", logicalId, result, affinity);
  }
  return result == 0 ? KERN_SUCCESS : KERN_FAILURE;
}

// This snapshot uses counters and register values saved by each CPU during initialization.
// The USB command worker prints it without reading another CPU's MMIO or changing interrupt state.
extern "C" void armcpu_dump_smp (void)
{
  static uint64_t previousTicks;
  static uint32_t previousTimers[ARMCPU_SMP_SLOTS];
  const unsigned count = static_cast<unsigned> (ml_get_max_cpu_number ()) + 1;
  const uint64_t ticks = counter ();
  uint64_t frequency;
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (frequency));
  IOLog ("ArmCpu: cpus=%u secondary-ready=%u conduit=%u IPI=%s timer=PPI27 tlb=inner-shareable\n",
         count, armcpu_smp_running, armcpu_smp_conduit,
         gRedistributorIpi ? "GICR-SGI0" : (gSpiIpi ? "SPI" : "ICC-SGI0"));
  IOLog ("ArmCpu: counter=%llu frequency=%llu elapsed=%llu GICD_CTLR=%x TYPER=%x\n",
         ticks, frequency, previousTicks == 0 ? 0 : ticks - previousTicks,
         armcpu_gic_boot[2], armcpu_gic_boot[3]);
  for (unsigned cpu = 0; cpu < count && cpu < ARMCPU_SMP_SLOTS; cpu++) {
    const uint32_t timerCount = armcpu_core_timer[cpu];
    IOLog ("ArmCpu: CPU %u affinity=%x seen=%x entry=%u step=%u online=%u fail=%u psci=%d timer=%u ipi=%u\n",
           cpu, armcpu_smp_mpidr[cpu], armcpu_smp_seen_mpidr[cpu], armcpu_secondary_entry[cpu],
           armcpu_smp_step[cpu], __atomic_load_n (&armcpu_scheduler_online[cpu], __ATOMIC_ACQUIRE),
           armcpu_smp_fail[cpu], armcpu_smp_psci_rc[cpu], armcpu_core_timer[cpu], armcpu_core_sgi[cpu]);
    IOLog ("ArmCpu: CPU %u GICR=%x group=%x enabled=%x waker=%x sre=%x ctlr=%x pmr=%x grp1=%x\n",
           cpu, armcpu_core_gic[cpu][0], armcpu_core_gic[cpu][1], armcpu_core_gic[cpu][2],
           armcpu_core_gic[cpu][3], armcpu_core_gic[cpu][4], armcpu_core_gic[cpu][5],
           armcpu_core_gic[cpu][6], armcpu_core_gic[cpu][7]);
    IOLog ("ArmCpu: CPU %u EL=%x SCTLR=%x TCR=%x MAIR=%x MIDR=%x\n", cpu,
           armcpu_smp_sys[cpu][0], armcpu_smp_sys[cpu][1], armcpu_smp_sys[cpu][2],
           armcpu_smp_sys[cpu][3], armcpu_smp_sys[cpu][4]);
    IOLog ("ArmCpu: CPU %u timer-delta=%u sample-ticks=%llu ctl=%llx tval=%d samples=%u expired=%u pending=%x active=%x\n",
           cpu, previousTicks == 0 ? 0 : timerCount - previousTimers[cpu],
           armcpu_core_timer_ticks[cpu], armcpu_core_timer_ctl[cpu], armcpu_core_timer_tval[cpu],
           armcpu_core_timer_samples[cpu], armcpu_core_timer_expired[cpu],
           armcpu_core_pending[cpu], armcpu_core_active[cpu]);
    previousTimers[cpu] = timerCount;
    for (unsigned target = 0; target < count && target < ARMCPU_SMP_SLOTS; target++) {
      IOLog ("ArmCpu: IPI %u->%u sent=%u first-sgi=%llx first-pending=%x\n", cpu, target,
             __atomic_load_n (&armcpu_core_ipi_sent[cpu][target], __ATOMIC_RELAXED),
             armcpu_ipi_first_sgi[cpu][target], armcpu_ipi_first_pending[cpu][target]);
    }
  }
  previousTicks = ticks;
}

const OSSymbol *ArmCpu::getCPUName (void)
{
  return cpuName;
}

// Readback after configuration: bit 0 group 1, bit 1 enabled, bit 2 edge, bits 8..15 priority; IROUTER separately.
static IOReturn attachSpi (uint32_t intid, bool edge, void (*handler) (void *), void *context,
                           uint32_t *readback, uint64_t *router, bool enable)
{
  if (gDist == 0 || armcpu_gic_ready == 0 || handler == nullptr) { return kIOReturnNotReady; }
  const unsigned interrupts = ((read32 (gDist, 4) & 31) + 1) * 32;
  if (intid < 32 || intid >= 1020 || intid >= interrupts) { return kIOReturnBadArgument; }
  const uint32_t used = __atomic_load_n (&gSpiUsed, __ATOMIC_ACQUIRE);
  for (uint32_t slot = 0; slot < used; slot++) {
    if (gSpi[slot].id == intid) { return kIOReturnExclusiveAccess; }
  }
  if (used >= ARMCPU_SPI_SLOTS) { return kIOReturnNoResources; }
  const uint32_t word = (intid / 32) * 4, bit = 1U << (intid % 32);
  write32 (gDist, 0x180 + word, bit); // ICENABLER while it is reconfigured
  if (!waitClear (gDist, 0, 1U << 31)) { return kIOReturnTimeout; }
  write32 (gDist, 0x80 + word, read32 (gDist, 0x80 + word) | bit); // IGROUPR: group 1 (RAZ/WI if secure owns it)
  *reinterpret_cast<volatile uint8_t *> (gDist + 0x400 + intid) = 0xa0;
  const unsigned cfg = 0xc00 + (intid / 16) * 4, shift = (intid % 16) * 2 + 1;
  write32 (gDist, cfg, (read32 (gDist, cfg) & ~(1U << shift)) | ((edge ? 1U : 0U) << shift));
  *reinterpret_cast<volatile uint64_t *> (gDist + 0x6000 + 8 * intid) = gBootAffinity;
  gSpi[used] = {intid, handler, context, 0};
  __atomic_store_n (&gSpiUsed, used + 1, __ATOMIC_RELEASE);
  __asm__ volatile ("dsb sy" ::: "memory");
  if (enable) {
    write32 (gDist, 0x100 + word, bit); // ISENABLER
    __asm__ volatile ("dsb sy" ::: "memory");
  }
  if (readback != nullptr) {
    *readback = ((read32 (gDist, 0x80 + word) & bit) ? 1U : 0U) | ((read32 (gDist, 0x100 + word) & bit) ? 2U : 0U) |
                (((read32 (gDist, cfg) >> shift) & 1U) << 2) |
                (static_cast<uint32_t> (*reinterpret_cast<volatile uint8_t *> (gDist + 0x400 + intid)) << 8);
  }
  if (router != nullptr) { *router = *reinterpret_cast<volatile uint64_t *> (gDist + 0x6000 + 8 * intid); }
  return kIOReturnSuccess;
}

// Driver startup threads serialize distributor register changes and handler publication.
// Interrupt dispatch reads the published entries without taking the registration lock.
extern "C" IOReturn armcpu_spi_attach (uint32_t intid, bool edge, void (*handler) (void *), void *context,
                                       uint32_t *readback, uint64_t *router)
{
  if (armcpu_gic_ready == 0 || gSpiRegistrationLock == nullptr) {
    return kIOReturnNotReady;
  }

  IOLockLock (gSpiRegistrationLock);
  IOReturn result = attachSpi (intid, edge, handler, context, readback, router, true);
  IOLockUnlock (gSpiRegistrationLock);

  return result;
}

// Registration publishes the callback while the distributor line remains disabled.
void ArmCpu::lateGicStep (unsigned step)
{
  uint64_t value = 0;
  IOLog ("ArmCpu: gicstep %u enter cpu=%u ready=%u dist=%p redist=%p\n", step, logicalId,
         (unsigned) armcpu_gic_ready, (void *) dist, (void *) redist);
  if (step == 0) {
    __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
    IOLog ("ArmCpu: gicstep 0 sre before=%llx\n", value);
    value |= 1;
    __asm__ volatile ("msr icc_sre_el1, %0\n\tisb" :: "r" (value) : "memory");
    __asm__ volatile ("mrs %0, icc_sre_el1" : "=r" (value));
    IOLog ("ArmCpu: gicstep 0 sre after=%llx\n", value);
    return;
  }
  if (step == 1) {
    __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (value));
    IOLog ("ArmCpu: gicstep 1 ctlr before=%llx\n", value);
    value &= ~2ULL;
    __asm__ volatile ("msr icc_ctlr_el1, %0" :: "r" (value) : "memory");
    value = 0xff;
    __asm__ volatile ("msr icc_pmr_el1, %0" :: "r" (value) : "memory");
    value = 0;
    __asm__ volatile ("msr icc_bpr1_el1, %0" :: "r" (value) : "memory");
    uint64_t ctlr = 0, pmr = 0, bpr = 0;
    __asm__ volatile ("mrs %0, icc_ctlr_el1" : "=r" (ctlr));
    __asm__ volatile ("mrs %0, icc_pmr_el1" : "=r" (pmr));
    __asm__ volatile ("mrs %0, icc_bpr1_el1" : "=r" (bpr));
    IOLog ("ArmCpu: gicstep 1 ctlr=%llx pmr=%llx bpr1=%llx\n", ctlr, pmr, bpr);
    return;
  }
  if (step == 2) {
    if (redist == 0 || dist == 0) {
      IOLog ("ArmCpu: gicstep 2 no mapping\n");
      return;
    }
    IOLog ("ArmCpu: gicstep 2 isenabler0 before=%08x distctlr=%08x\n",
           read32 (redist + 0x10000, 0x100), read32 (dist, 0));
    write32 (redist + 0x10000, 0x100, 1U);   // SGI 0 only: PPI 27 panics XNU
    write32 (dist, 0, read32 (dist, 0) | 0x12U);
    __asm__ volatile ("dsb sy" ::: "memory");
    IOLog ("ArmCpu: gicstep 2 isenabler0=%08x distctlr=%08x\n",
           read32 (redist + 0x10000, 0x100), read32 (dist, 0));
    return;
  }
  if (step == 3) {
    value = 1;
    IOLog ("ArmCpu: gicstep 3 igrpen1 before=%llx\n", [] {
      uint64_t current = 0;
      __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (current));
      return current;
    } ());
    __asm__ volatile ("msr icc_igrpen1_el1, %0\n\tdsb sy\n\tisb" :: "r" (value) : "memory");
    uint64_t after = 0;
    __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (after));
    armcpu_gic_ready = 1;
    IOLog ("ArmCpu: gicstep 3 igrpen1=%llx ready=%u\n", after, (unsigned) armcpu_gic_ready);
    return;
  }
  IOLog ("ArmCpu: gicstep %u unknown\n", step);
}

extern "C" uint32_t armcpu_sgi_self (uint32_t intid)
{
  uint64_t mpidr = 0;
  __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (mpidr));
  const uint64_t aff0 = mpidr & 0xffULL;
  const uint64_t aff1 = (mpidr >> 8) & 0xffULL;
  const uint64_t aff2 = (mpidr >> 16) & 0xffULL;
  const uint64_t aff3 = (mpidr >> 32) & 0xffULL;
  if (aff0 >= 16) {
    return 92;
  }
  const uint64_t value = (aff3 << 48) | (aff2 << 32) | (aff1 << 16) |
                         ((static_cast<uint64_t> (intid & 0xf) ) << 24) | (1ULL << aff0);
  __asm__ volatile ("msr icc_sgi1r_el1, %0\n\tdsb sy\n\tisb" :: "r" (value) : "memory");
  return 0;
}

extern "C" uint32_t armcpu_irq_state (uint32_t *daif, uint32_t *igrpen1, uint32_t *pmr)
{
  uint64_t d = 0, ig = 0, p = 0;
  __asm__ volatile ("mrs %0, daif" : "=r" (d));
  __asm__ volatile ("mrs %0, icc_igrpen1_el1" : "=r" (ig));
  __asm__ volatile ("mrs %0, icc_pmr_el1" : "=r" (p));
  if (daif != nullptr) { *daif = static_cast<uint32_t> (d); }
  if (igrpen1 != nullptr) { *igrpen1 = static_cast<uint32_t> (ig); }
  if (pmr != nullptr) { *pmr = static_cast<uint32_t> (p); }
  return armcpu_gic_ready;
}

extern "C" uint32_t armcpu_gic_step (uint32_t step)
{
  const uint32_t boot = static_cast<uint32_t> (ml_get_boot_cpu_number ());
  ArmCpu *cpu = __atomic_load_n (&gHalCpu[boot < ARMCPU_SMP_SLOTS ? boot : 0], __ATOMIC_ACQUIRE);
  if (cpu == nullptr) {
    return 91;
  }
  cpu->lateGicStep (step);
  return armcpu_gic_ready;
}

extern "C" uint32_t armcpu_gic_late_bringup (uint32_t timer)
{
  const uint32_t boot = static_cast<uint32_t> (ml_get_boot_cpu_number ());
  ArmCpu *cpu = __atomic_load_n (&gHalCpu[boot < ARMCPU_SMP_SLOTS ? boot : 0], __ATOMIC_ACQUIRE);
  if (cpu == nullptr) {
    return 91;
  }
  cpu->lateBringUp (timer != 0);
  return armcpu_gic_ready;
}

extern "C" IOReturn armcpu_spi_register (uint32_t intid, bool edge, void (*handler) (void *), void *context)
{
  if (armcpu_gic_ready == 0 || gSpiRegistrationLock == nullptr) {
    return kIOReturnNotReady;
  }

  IOLockLock (gSpiRegistrationLock);
  IOReturn result = attachSpi (intid, edge, handler, context, nullptr, nullptr, false);
  IOLockUnlock (gSpiRegistrationLock);

  return result;
}

// Enable and disable only use write-one distributor registers after registration.
// They are also callable by an interrupt handler and never take a sleeping lock.
static IOReturn setSpiEnabled (uint32_t intid, bool enabled)
{
  if (gDist == 0 || armcpu_gic_ready == 0) {
    return kIOReturnNotReady;
  }

  const uint32_t used = __atomic_load_n (&gSpiUsed, __ATOMIC_ACQUIRE);
  bool registered = false;
  for (uint32_t slot = 0; slot < used; ++slot) {
    if (gSpi[slot].id == intid) {
      registered = true;
      break;
    }
  }
  if (!registered) {
    return kIOReturnNotFound;
  }

  const uint32_t word = (intid / 32) * 4;
  const uint32_t bit = 1U << (intid % 32);
  __asm__ volatile ("dsb sy" ::: "memory");
  write32 (gDist, (enabled ? 0x100 : 0x180) + word, bit);
  __asm__ volatile ("dsb sy" ::: "memory");
  if (!enabled && !waitClear (gDist, 0, 1U << 31)) {
    return kIOReturnTimeout;
  }

  const bool actual = (read32 (gDist, 0x100 + word) & bit) != 0;
  return actual == enabled ? kIOReturnSuccess : kIOReturnIOError;
}

extern "C" IOReturn armcpu_spi_enable (uint32_t intid)
{
  return setSpiEnabled (intid, true);
}

extern "C" IOReturn armcpu_spi_disable (uint32_t intid)
{
  return setSpiEnabled (intid, false);
}

extern "C" uint64_t armcpu_spi_count (uint32_t intid)
{
  const uint32_t used = __atomic_load_n (&gSpiUsed, __ATOMIC_ACQUIRE);
  for (uint32_t slot = 0; slot < used; slot++) {
    if (gSpi[slot].id == intid) { return gSpi[slot].count; }
  }
  return 0;
}

// Pends the scheduler's SGI0 on this CPU exactly as signalCPU() does, but without
// taking any IOKit lock: the HAL IPI path runs with interrupts masked and can be
// reached from the debugger/panic paths.
void
ArmCpu::pendIpi (void)
{
  /* UNIXNU 2026-11-12: count what the HAL path actually arms. Paired with the SGI receive
   * counter this says whether a lost wakeup is "never armed" or "armed but not delivered". */
  __atomic_fetch_add (&armcpu_ipi_pended, 1ULL, __ATOMIC_RELAXED);
  if (logicalId < ARMCPU_SMP_SLOTS) {
    __atomic_fetch_add (&armcpu_ipi_pended_cpu[logicalId], 1ULL, __ATOMIC_RELAXED);
  }
  if (gSpiIpi) { spiIpiSend (gDist, logicalId & 7); return; }
  if (redist != 0) {
    // GICv3 GICR_ISPENDR0: non-secure SGI0 pending on the target frame.
    __asm__ volatile ("dsb ishst" ::: "memory");
    write32 (redist + 0x10000, 0x200, 1U);
    __asm__ volatile ("dsb sy" ::: "memory");
    return;
  }
  uint64_t aff = affinity;
  uint64_t sgi = ((aff & 0xff00000000ULL) << 16) | ((aff & 0xff0000) << 16) |
                 ((aff & 0xff00) << 8) | (1ULL << (aff & 0xff));
  __asm__ volatile ("dsb ishst" ::: "memory");
  __asm__ volatile ("msr icc_sgi1r_el1, %0" :: "r" (sgi) : "memory");
  __asm__ volatile ("isb" ::: "memory");
}

extern "C" void
armcpu_hal_signal (unsigned int cpu_mpidr, unsigned int type)
{
  if (type == 2) { return; }   // retraction: nothing is armed ahead of the SGI
  for (uint32_t slot = 0; slot < ARMCPU_SMP_SLOTS; slot++) {
    ArmCpu *cpu = __atomic_load_n (&gHalCpu[slot], __ATOMIC_ACQUIRE);
    if (cpu != nullptr && cpu->signalTarget () == cpu_mpidr) { cpu->pendIpi (); return; }
  }
  /* UNIXNU 2026-11-12: a signal that matches no registered core is dropped here, and the
   * target's run queue then keeps a runnable thread forever while every CPU sits in
   * machine_idle. Count them and remember the last mpidr: if this stays non-zero the
   * kernel and the device tree disagree about the affinity encoding. */
  __atomic_fetch_add (&armcpu_ipi_unmatched, 1ULL, __ATOMIC_RELAXED);
  __atomic_store_n (&armcpu_ipi_unmatched_mpidr, (uint64_t)cpu_mpidr, __ATOMIC_RELAXED);
  for (uint32_t slot = 0; slot < ARMCPU_SMP_SLOTS; slot++) {
    ArmCpu *cpu = __atomic_load_n (&gHalCpu[slot], __ATOMIC_ACQUIRE);
    if (cpu != nullptr) { __atomic_store_n (&armcpu_ipi_first_affinity[slot], cpu->signalTarget (), __ATOMIC_RELAXED); }
  }
}
