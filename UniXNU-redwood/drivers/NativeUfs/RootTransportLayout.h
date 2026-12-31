// SPDX-License-Identifier: BSD-2-Clause-Patent
enum : uint32_t {
  kUcdOffset = 4096,
  kRspOffset = 512,
  kPrdtOffset = 1024,
  kDataOffset = 8192,
  // Bring-up: a 128 KiB data window needs a 34-page physically contiguous run, and at this point
  // in boot the free lists are too fragmented for that: vm_page_find_contiguous spins on
  // MAX_CONSIDERED_BEFORE_YIELD instead of failing. 32 KiB needs ten pages, which the allocator
  // finds immediately, and the transfer path already chunks by kDataMax / 4096.
  kDataMax = 4096,
  kDmaBytes = kDataOffset + kDataMax,
  // Parser scratch, independent of the DMA window: the GPT entry array alone is 16 KiB,
  // and shrinking kDataMax must not shrink the buffers that hold a multi-block read.
  kScratchBytes = 65536,
};
