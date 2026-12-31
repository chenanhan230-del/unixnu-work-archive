// SPDX-License-Identifier: BSD-2-Clause-Patent
// Root queue takeover; shared with the host fault-injection harness.
static bool hostWaitRegister (unsigned offset, uint32_t mask, uint32_t value)
{
  uint64_t deadline;
  clock_interval_to_deadline (100, kMillisecondScale, &deadline);
  do {
    if ((read32 (gHost.hc, offset) & mask) == value) return true;
    ufsSpinDelay (10);
  } while (mach_absolute_time () < deadline);
  return false;
}

static bool hostStopQueue (const char **why)
{
  IOLog ("NativeUfs: stop queue entry hce=%08x hcs=%08x utrl=%08x utmrl=%08x is=%08x\n",
    read32 (gHost.hc, 0x34), read32 (gHost.hc, 0x30), read32 (gHost.hc, 0x58),
    read32 (gHost.hc, 0x78), read32 (gHost.hc, 0x20));
  // Confirm the firmware has no active transfer/task before changing its
  // request list or the storage stream's SMMU routing.
  if (!(read32 (gHost.hc, 0x34) & 1) || (read32 (gHost.hc, 0x30) & 0x0f) != 0x0f) {
    recordTransport (kIOReturnNotReady, 15);
    *why = "controller not ready for takeover";
    return false;
  }
  if (read32 (gHost.hc, 0x58) || read32 (gHost.hc, 0x78)) {
    recordTransport (kIOReturnBusy, 15);
    *why = "firmware request outstanding";
    return false;
  }
  if (read32 (gHost.hc, 0x20) & kUfsFatalStatus) {
    recordTransport (kIOReturnIOError, 15);
    *why = "firmware controller error";
    return false;
  }
  hostWrite (0x24, 0);
  hostWrite (0x60, 0);
  IOLog ("NativeUfs: stop queue wrote HCE=0; 0x60 now %08x\n", read32 (gHost.hc, 0x60));
  if (!hostWaitRegister (0x60, 1, 0)) {
    IOLog ("NativeUfs: stop queue timeout 0x60=%08x\n", read32 (gHost.hc, 0x60));
    recordTransport (kIOReturnTimeout, 15);
    *why = "request list stop";
    return false;
  }
  IOLog ("NativeUfs: stop queue done 0x60=%08x hcs=%08x\n", read32 (gHost.hc, 0x60), read32 (gHost.hc, 0x30));
  return true;
}

static bool hostStartQueue (const char **why)
{
  hostWrite (0x50, static_cast<uint32_t> (gHost.phys));
  hostWrite (0x54, static_cast<uint32_t> (gHost.phys >> 32));
  if (read32 (gHost.hc, 0x50) != uint32_t (gHost.phys) ||
      read32 (gHost.hc, 0x54) != uint32_t (gHost.phys >> 32)) {
    recordTransport (kIOReturnIOError, 15);
    *why = "request list address";
    return false;
  }
  IOLog ("NativeUfs: start queue base=%08x%08x hcs=%08x\n", read32 (gHost.hc, 0x54),
    read32 (gHost.hc, 0x50), read32 (gHost.hc, 0x30));
  gRootDiagnostic.isBefore = read32 (gHost.hc, 0x20);
  hostWrite (0x20, gRootDiagnostic.isBefore);
  hostWrite (0x60, 1);
  if (!hostWaitRegister (0x60, 1, 1) || !hostWaitRegister (0x30, 3, 3)) {
    IOLog ("NativeUfs: start queue timeout 0x60=%08x hcs=%08x\n",
      read32 (gHost.hc, 0x60), read32 (gHost.hc, 0x30));
    recordTransport (kIOReturnTimeout, 15);
    *why = "request list ready";
    return false;
  }
  return true;
}
