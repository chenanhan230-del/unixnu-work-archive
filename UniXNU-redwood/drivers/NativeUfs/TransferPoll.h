// SPDX-License-Identifier: BSD-2-Clause-Patent
// Single-slot completion policy. Port supplies ordered MMIO, invalidate-only
// descriptor reads, a monotonic deadline and bounded pacing. No resubmission.
enum class UfsTransferEnd { Completed, Fatal, Timeout };
// Plain spin on the architected counter. IODelay() can block (not spin) when interrupts are enabled,
// the preemption level is zero and the interval exceeds the CPU's idle latency, and a blocked wakeup
// needs a timer tick that this port does not deliver. Scale comes from CNTFRQ, read once.
static void ufsSpinDelay (uint32_t microseconds)
{
  static uint64_t ticks_per_microsecond;
  if (!ticks_per_microsecond) {
    uint64_t frequency = 0;
    __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (frequency));
    ticks_per_microsecond = frequency ? (frequency + 500000) / 1000000 : 19;
    if (!ticks_per_microsecond) ticks_per_microsecond = 19;
  }
  const uint64_t deadline = mach_absolute_time () + uint64_t (microseconds) * ticks_per_microsecond;
  while (mach_absolute_time () < deadline) {
    __asm__ volatile ("nop" ::: "memory");
  }
}

// Set while discovery runs an experiment with interrupts disabled: an IOLog from that context can
// spin forever on the console lock, which looks exactly like a hung transfer (2026-11-09).
static volatile uint32_t gUfsQuiet;
// Optional progress sink: an experiment points this at its state word to record exactly which step of
// a transfer hangs. Null during normal operation, so ufsStage() is a single test.
static volatile uint32_t *gUfsStageSink;
static inline void ufsStage (uint32_t value) { if (gUfsStageSink) *gUfsStageSink = value; }

struct UfsTransferPoll {
  uint32_t polls = 0, doorbellSeen = 0, interruptSeen = 0, ocs = 15;
};
static constexpr uint32_t kUfsFatalStatus = 0x71880U;
static constexpr uint32_t kUfsPollCap = 2000000U;

template <class Port>
static UfsTransferEnd pollUfsTransfer(Port &port, UfsTransferPoll &state)
{
  for (;;) {
    ++state.polls;
    ufsStage (341);                     // about to read the doorbell register
    uint32_t doorbell = port.doorbell();
    ufsStage (342);                     // about to read the interrupt status register
    state.doorbellSeen |= doorbell;
    state.interruptSeen |= port.interrupt();
    ufsStage (343);                     // about to inspect the status codes we already read
    if (state.interruptSeen & kUfsFatalStatus) return UfsTransferEnd::Fatal;
    if (!(doorbell & 1)) {
      state.ocs = port.completedOcs();
      // A zero doorbell alone does not prove that this command was accepted.
      // Also allow a completion so fast that software never observes DB=1.
      if (state.ocs != 15) return UfsTransferEnd::Completed;
    }
    ufsStage (344);                     // about to read the completion OCS word
    if (port.expired()) return UfsTransferEnd::Timeout;
    ufsStage (345);                     // about to pace the next poll
    if (state.polls >= kUfsPollCap) {
      // Safety net: if the deadline arithmetic is unusable this early the loop above never expires.
      if (!gUfsQuiet) {
        IOLog ("NativeUfs: transfer poll cap db=%08x is=%08x ocs=%u polls=%u now=%llu\n",
          port.doorbell(), port.interrupt(), state.ocs, state.polls, mach_absolute_time ());
      }
      return UfsTransferEnd::Timeout;
    }
    port.delay();
    ufsStage (346);
  }
}
