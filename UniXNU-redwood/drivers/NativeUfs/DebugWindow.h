// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Phase 1 bring-up: validate the IOStorageFamily publication path without a root image.
//
// With no SHNGROOT manifest in userdata the driver normally refuses to publish anything, which
// leaves IOBlockStorageDriver / IOMedia / doAsyncReadWrite completely unexercised. The boot arg
// "native-ufs-debug-window=<MiB>" publishes two synthetic read-only windows named SystemOS and OS
// over the partition's own first megabytes instead, so the whole chain can be proven while
// nothing on the device is written.
//
// Every safety property here is deliberate:
//   * a valid manifest always wins: the fallback only runs where publication would have failed;
//   * the windows must fit entirely inside userdata, so no read can leave the partition;
//   * gStoreGeometry stays invalid, so no persistent-store or GPT rewrite code path arms itself;
//   * each bypass point logs "DEBUG WINDOW", so such a log can never be mistaken for a verified
//     boot, and the owner policy, signature and per-block hash gates are visibly skipped.
static unsigned gDebugWindowMiB = 0;     // 0 disables the fallback entirely
static bool gDebugWindowActive = false;  // set only once the synthetic layout is accepted
static uint64_t gDebugWindowStart[4] = {};
static uint64_t gDebugWindowLength[4] = {};

// Windows start 1 MiB into userdata: the same alignment the real image uses, and clear of the
// manifest block the parser reads at partition offset 0.
static constexpr uint64_t kDebugWindowBase = 0x100000;

static bool ufsSynthesizeDebugLayout (RootLayout *layout, unsigned mib)
{
  if (!layout || !mib || layout->userdataLast < layout->userdataFirst) {
    return false;
  }
  const uint64_t bytes = uint64_t (mib) * 0x100000;
  const uint64_t partitionBytes = (layout->userdataLast - layout->userdataFirst + 1) * 4096ULL;
  if (bytes < 4096 || 2 * bytes > partitionBytes || kDebugWindowBase > partitionBytes - 2 * bytes) {
    return false;
  }
  static const char *const names[2] = { "SystemOS", "OS" };
  bzero (layout->window, sizeof (layout->window));
  for (unsigned index = 0; index < 2; ++index) {
    strlcpy (layout->window[index].name, names[index], sizeof (layout->window[index].name));
    layout->window[index].offset = kDebugWindowBase + index * bytes;
    layout->window[index].size = bytes;
  }
  layout->windows = 2;
  layout->imageBytes = 0;
  return true;
}

// IOStorageFamily is a prelinked kext, so this object cannot name IOStorage::gMetaClass: the kernel
// link has no such symbol and the storage bindings only carry IOBlockStorageDevice. Resolve the
// metaclass by name instead and let the runtime verify the cast.
static IOStorage *ufsMediaAsStorage (IOService *media)
{
  const OSSymbol *name = OSSymbol::withCString ("IOStorage");
  if (!name) return nullptr;
  const OSMetaClass *meta = OSMetaClass::getMetaClassWithName (name);
  name->release ();
  OSMetaClassBase *object = meta ? OSMetaClass::safeMetaCast (media, meta) : nullptr;
  return object ? static_cast<IOStorage *> (static_cast<OSObject *> (object)) : nullptr;
}

struct UfsDebugRead {
  volatile int done;
  IOReturn status;
  UInt64 bytes;
};

static void ufsDebugReadDone (void *target, void *, IOReturn status, UInt64 actual)
{
  UfsDebugRead *state = static_cast<UfsDebugRead *> (target);
  state->status = status;
  state->bytes = actual;
  state->done = 1;
}

// Prove the published stack answers end to end: IOMedia -> IOBlockStorageDriver -> this device's
// doAsyncReadWrite -> hostRead4k, then compare the first block against a direct controller read.
static void ufsDebugReadTest (unsigned index, IOService *media, IOService *client)
{
  static const char *const label = "DEBUG WINDOW read";
  IOStorage *storage = ufsMediaAsStorage (media);
  IOBufferMemoryDescriptor *buffer = IOBufferMemoryDescriptor::withCapacity (4096, kIODirectionIn, true);
  if (!storage || !buffer) {
    IOLog ("NativeUfs: %s: no %s buffer\n", label, storage ? "transfer" : "storage");
    OSSafeReleaseNULL (buffer);
    return;
  }
  UfsDebugRead state = { 0, kIOReturnError, 0 };
  IOStorageCompletion completion = { &state, ufsDebugReadDone, nullptr };
  IOStorageAttributes attributes = {};
  // A media serves I/O only while a client holds it open; without this the read comes back as
  // kIOReturnNotOpen (0xe00002cd) and never reaches this driver's doAsyncReadWrite.
  bool opened = storage->open (client, 0, kIOStorageAccessReader);
  storage->read (client, 0, buffer, &attributes, &completion);
  for (unsigned tick = 0; tick < 2000 && !state.done; ++tick) {
    ufsSpinDelay (1000);
  }
  if (opened) {
    storage->close (client, 0);
  }
  IOReturn directStatus = hostRead4k (0, gDebugWindowStart[index] / 4096, 1, gScratch);
  const void *got = buffer->getBytesNoCopy ();
  bool match = state.done && state.status == kIOReturnSuccess &&
               directStatus == kIOReturnSuccess && got && memcmp (got, gScratch, 4096) == 0;
  uint32_t first = 0, second = 0;
  if (got) {
    memcpy (&first, got, 4);
    memcpy (&second, gScratch, 4);
  }
  IOLog ("NativeUfs: %s window=%u done=%u status=%x bytes=%llu direct=%d match=%d open=%u word=%08x/%08x\n",
         label, index, unsigned (state.done), unsigned (state.status),
         (unsigned long long) state.bytes, int (directStatus), int (match), unsigned (opened),
         first, second);
  buffer->release ();
}
