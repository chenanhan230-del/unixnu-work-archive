/* Shared by XNULOADER and the Redwood framebuffer. All offsets are from the EFI allocation. */
#ifndef HAKIOS_DISPLAY_HANDOFF_H
#define HAKIOS_DISPLAY_HANDOFF_H

#include <stdint.h>

#define HAKIOS_FB_ADT_PROPERTY  "hakios-display-buffers"
#define HAKIOS_FB_MAGIC         UINT64_C(0x3142465744524b48)
#define HAKIOS_FB_ALIGN         0x4000u
#define HAKIOS_FB_WIDTH         1080u
#define HAKIOS_FB_HEIGHT        2400u
#define HAKIOS_FB_STRIDE        (HAKIOS_FB_WIDTH * 4u)
#define HAKIOS_FB_BYTES         (HAKIOS_FB_STRIDE * HAKIOS_FB_HEIGHT)
#define HAKIOS_FB_SLOT_BYTES    ((HAKIOS_FB_BYTES + HAKIOS_FB_ALIGN - 1) & ~(HAKIOS_FB_ALIGN - 1))
#define HAKIOS_FB_SLOTS         2u
#define HAKIOS_FB_SNAPSHOT      (HAKIOS_FB_ALIGN + HAKIOS_FB_SLOTS * HAKIOS_FB_SLOT_BYTES)
#define HAKIOS_FB_RESERVE       (HAKIOS_FB_SNAPSHOT + HAKIOS_FB_SLOT_BYTES)

struct hakios_display_handoff {
	uint64_t magic;
	uint8_t reserved[120];
	/* Separate cache lines. The loader writes request, the presenter writes completed. */
	uint32_t request __attribute__((aligned(128)));
	uint32_t completed __attribute__((aligned(128)));
	uint32_t visible_slot;  /* 0 = firmware framebuffer, 1 or 2 = last confirmed slot */
};

#endif
