// SPDX-License-Identifier: BSD-2-Clause-Patent
// UFS per-command cost experiment, run from discovery, read back through the console (`ufsx`).
//
// Facts to explain (2026-11-09):
//   one 4096-byte READ(10): 10.04 ms total, submit 5.05 ms + completion wait 4.99 ms, ~1200 polls
//   one NOP OUT (no data):  ~10.4 ms   -> the cost is per command, not per byte
// A no-data command cannot cost 10 ms on a healthy link, so the suspects are:
//   (1) completion-poll pacing: each poll pays IODelay(2) plus three MMIO reads, and ~1200 polls at
//       ~4 us is exactly the 5 ms the completion wait reports - the loop may be the clock;
//   (2) the link or device waking up per command (auto-hibernate, device power condition);
//   (3) the M-PHY still in PWM, where a 4 KiB payload alone takes ~11 ms at 3 Mbit/s.
// One boot separates them: the same 3 NOP + 3 read timing at poll delay 2 us / 0 us / 1 us, then the
// same timing after PA_HIBERNATE is cleared and the gear raised to HS-G1 and then HS-G4.
//
// ABSOLUTE RULE - this code must not log. Discovery runs with interrupts disabled; an IOLog from
// there takes the console lock, which the USB thread may hold, and on one CPU that thread cannot run
// until this context yields. That deadlock looked exactly like a hung UFS command (2026-11-09,
// stage 104: the fifth command of a 9-NOP warm-up, with the console heartbeats still ticking).
// So: submit logging is turned off, no IOLog here, and every measurement lands in gUfsLinkState,
// which the console command `ufsx` reads without touching any hardware.
//
// UIC command interface (already used by RuntimeQueue.h/runtimeReadLink):
//   UICCMD 0x90  opcode 1 = DME_GET, 2 = DME_SET
//   UICCMDARG1 0x94  attribute id << 16, generation selector in the low nibble
//   UICCMDARG2 0x98  written 0; after completion the raw result word
//   UICCMDARG3 0x9c  written with the value for DME_SET; after completion the value for DME_GET
//   completion: IS bit 0x400 (0x20) and HCS bit 3 (0x30) back to 1, acknowledged by writing 0x400

namespace {

enum : uint8_t {
  kUicDmeGet = 0x01,
  kUicDmeSet = 0x02,
};

// UniPro attribute ids (JESD220 Annex B, the same ids Linux ufshcd.h uses).
enum : uint32_t {
  kPaTxTermination = 0x1560,
  kPaMaxTxHsGear   = 0x1567,
  kPaTxGear        = 0x1568,
  kPaPwrMode       = 0x1569,
  kPaHsseries      = 0x156a,
  kPaRxTermination = 0x1580,
  kPaMaxRxHsGear   = 0x1582,
  kPaRxGear        = 0x1583,
  kPaHibernate     = 0x15a7,
};

// Stage numbers are recorded *before* each risky step, so a stall leaves the last stage behind.
enum : uint32_t {
  kStageIdle       = 0,
  kStageEnter      = 1,
  kStageDelay2     = 10,
  kStageDelay2Done = 11,
  kStageDelay0     = 12,
  kStageDelay0Done = 13,
  kStageDelay1     = 14,
  kStageDelay1Done = 15,
  kStageAttrsPwm   = 16,
  kStageAttrsPwm2  = 17,
  kStageHs1        = 20,
  kStageHs1Done    = 21,
  kStageHs1Time    = 22,
  kStageHs1Time2   = 23,
  kStageHs4        = 30,
  kStageHs4Done    = 31,
  kStageHs4Time    = 32,
  kStageHs4Time2   = 33,
  kStageDone       = 99,
};

struct LinkUic {
  static int call (uint8_t command, uint32_t attr, uint32_t value, uint32_t *result)
  {
    if (result) *result = 0xdeadbeefU;
    if (!gHost.ready || gHost.poisoned) return -1;
    if (!hostWaitRegister (0x30, 8, 8)) return -1;
    hostWrite (0x20, 0x400);
    hostWrite (0x94, (attr & 0xffffU) << 16);
    hostWrite (0x98, 0);
    hostWrite (0x9c, value);
    hostWrite (0x90, command);
    uint64_t deadline = 0;
    clock_interval_to_deadline (100, kMillisecondScale, &deadline);
    for (;;) {
      if ((read32 (gHost.hc, 0x20) & 0x400) && (read32 (gHost.hc, 0x30) & 8)) break;
      if (mach_absolute_time () >= deadline) {
        hostWrite (0x20, 0x400);
        return -2;
      }
      ufsSpinDelay (10);
    }
    if (result) *result = read32 (gHost.hc, 0x9c);
    hostWrite (0x20, 0x400);
    return 0;
  }

  static uint32_t get (uint32_t attr)
  {
    uint32_t value = 0;
    (void)call (kUicDmeGet, attr, 0, &value);
    return value;
  }

  static int set (uint32_t attr, uint32_t value)
  {
    return call (kUicDmeSet, attr, value, nullptr);
  }
};

} // namespace

// [0] stage, [1] flags (bit0 ready, bit1 poisoned), [2..3] pwm nop/rd, [4..5] d0, [6..7] d1,
// [8..9] hs1, [10..11] hs4, [12] pwr before hs1, [13] pwr after hs1, [14] pwr after hs4,
// [15..16] attribute words, [17] hs1 step codes, [18] hs4 step codes, [19] run counters.
static uint64_t gUfsLinkState[20];

// Live probe word: the transfer path writes its step here while an experiment runs, so a hang inside
// one command is visible even though nothing can be logged from that context.
static volatile uint32_t gUfsProbeStage;

extern "C" uint64_t *native_ufs_link_state (void)
{
  return gUfsLinkState;
}

extern "C" uint32_t native_ufs_probe_stage (void)
{
  return gUfsProbeStage;
}

namespace {

static void linkTiming (unsigned slot, uint32_t stageDone, uint32_t stageBase)
{
  static uint8_t block[kDataMax] __attribute__((aligned(4096)));
  uint64_t read = 0;
  uint32_t reads = 0;
  gUfsLinkState[0] = stageBase;                  // about to read the timebase
  uint64_t start = mach_absolute_time ();
  gUfsLinkState[0] = stageBase + 1;              // timebase ok, about to issue read 0
  for (unsigned index = 0; index < 3; index++) {
    gUfsLinkState[0] = stageBase + 2 + index * 2;
    if (hostRead4k (0, 3U + index, 1, block) != kIOReturnSuccess) break;
    reads++;
  }
  gUfsLinkState[0] = stageBase + 8;              // reads done, about to read the timebase again
  if (reads) read = (mach_absolute_time () - start) / reads;
  gUfsLinkState[slot] = 0;   // NOP OUT after discovery is not reliable on this port
  gUfsLinkState[slot + 1] = read;
  gUfsLinkState[19] = reads;
  gUfsLinkState[0] = stageDone;
}

// HS entry for `gear` (1..4); returns the first four step codes packed as bytes.
static uint32_t linkHs (uint32_t gear, uint32_t *tail)
{
  int steps[7];
  steps[0] = LinkUic::set (kPaHibernate, 0);
  steps[1] = LinkUic::set (kPaTxTermination, 1);
  steps[2] = LinkUic::set (kPaRxTermination, 1);
  steps[3] = LinkUic::set (kPaHsseries, gear >= 4 ? 1U : 0U);
  steps[4] = LinkUic::set (kPaTxGear, gear);
  steps[5] = LinkUic::set (kPaRxGear, gear);
  steps[6] = LinkUic::set (kPaPwrMode, (2U << 4) | gear);   // 2 = HS, low nibble = gear
  ufsSpinDelay (20000);
  if (tail) {
    *tail = (uint32_t (uint8_t (steps[4]))) |
            (uint32_t (uint8_t (steps[5])) << 8) |
            (uint32_t (uint8_t (steps[6])) << 16);
  }
  return (uint32_t (uint8_t (steps[0]))) |
         (uint32_t (uint8_t (steps[1])) << 8) |
         (uint32_t (uint8_t (steps[2])) << 16) |
         (uint32_t (uint8_t (steps[3])) << 24);
}

} // namespace

// Called once from discovery, right after the host is declared ready. Silent by design.
extern "C" uint32_t native_ufs_link_experiment (void)
{
  gUfsLinkState[0] = kStageEnter;
  if (!gHost.ready) {
    gUfsLinkState[1] = 2;
    return 1;
  }
  // Record the interrupt state we were called in (informational): the pacing is a plain spin, so the
  // measurement no longer depends on which branch of _clock_delay_until_deadline XNU would pick.
  uint64_t daif = 0;
  __asm__ volatile ("mrs %0, daif" : "=r" (daif));
  gUfsLinkState[1] = (gUfsLinkState[1] & ~0xff00ULL) | ((daif & 0xffULL) << 8);
  // No console writes from this context: see the deadlock note at the top of the file.
  gUfsSubmitLogBudget = 0;
  gUfsQuiet = 1;
  gUfsStageSink = &gUfsProbeStage;

  // (0) Sanity: is the tick source itself alive, and does IODelay return? The poll loop was seen
  // stalling inside port.delay(), so measure the two separately before trusting any timing below.
  gUfsLinkState[0] = 400;
  const uint64_t t0 = mach_absolute_time ();
  gUfsLinkState[0] = 401;
  uint64_t v0 = 0, v1 = 0;
  __asm__ volatile ("isb; mrs %0, cntvct_el0" : "=r" (v0));
  for (unsigned round = 0; round < 10; round++) {
    gUfsLinkState[0] = 402 + round;
    ufsSpinDelay (10);
  }
  gUfsLinkState[0] = 412;
  __asm__ volatile ("isb; mrs %0, cntvct_el0" : "=r" (v1));
  const uint64_t t1 = mach_absolute_time ();
  gUfsLinkState[0] = 413;
  gUfsLinkState[2] = t1 - t0;      // mach_absolute_time over 10 x IODelay(10)
  gUfsLinkState[3] = v1 - v0;      // raw CNTVCT over the same loop

  // (1) Is the completion poll's own pacing the per-command cost?
  gUfsPollDelayUs = 2;
  gUfsLinkState[0] = kStageDelay2;
  linkTiming (2, kStageDelay2Done, 200);
  gUfsPollDelayUs = 0;
  gUfsLinkState[0] = kStageDelay0;
  linkTiming (4, kStageDelay0Done, 220);
  gUfsPollDelayUs = 1;
  gUfsLinkState[0] = kStageDelay1;
  linkTiming (6, kStageDelay1Done, 240);
  gUfsPollDelayUs = 2;

  gUfsLinkState[0] = kStageAttrsPwm;
  gUfsLinkState[12] = LinkUic::get (kPaPwrMode);
  gUfsLinkState[15] = uint64_t (LinkUic::get (kPaTxGear)) |
                      (uint64_t (LinkUic::get (kPaRxGear)) << 8) |
                      (uint64_t (LinkUic::get (kPaMaxTxHsGear)) << 16) |
                      (uint64_t (LinkUic::get (kPaMaxRxHsGear)) << 24);
  gUfsLinkState[16] = uint64_t (LinkUic::get (kPaTxTermination)) |
                      (uint64_t (LinkUic::get (kPaRxTermination)) << 8) |
                      (uint64_t (LinkUic::get (kPaHsseries)) << 16) |
                      (uint64_t (LinkUic::get (kPaHibernate)) << 24);
  gUfsLinkState[0] = kStageAttrsPwm2;

  // (2) Link side: clear hibernate, raise the gear to HS-G1, then to HS-G4.
  uint32_t tail = 0;
  gUfsLinkState[0] = kStageHs1;
  gUfsLinkState[17] = linkHs (1, &tail);
  gUfsLinkState[13] = LinkUic::get (kPaPwrMode);
  gUfsLinkState[0] = kStageHs1Done;
  gUfsLinkState[0] = kStageHs1Time;
  linkTiming (8, kStageHs1Time2, 260);

  gUfsLinkState[0] = kStageHs4;
  gUfsLinkState[18] = linkHs (4, &tail);
  gUfsLinkState[14] = LinkUic::get (kPaPwrMode);
  gUfsLinkState[0] = kStageHs4Done;
  gUfsLinkState[0] = kStageHs4Time;
  linkTiming (10, kStageHs4Time2, 280);

  gUfsLinkState[1] = (gHost.ready ? 1ULL : 0ULL) | (gHost.poisoned ? 2ULL : 0ULL);
  gUfsLinkState[0] = kStageDone;
  // Restore the boot path's logging so later discovery output still reaches the console.
  gUfsQuiet = 0;
  gUfsStageSink = nullptr;
  gUfsSubmitLogBudget = 8;
  return 0;
}
