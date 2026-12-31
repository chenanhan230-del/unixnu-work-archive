/*
 * Battery monitor for Xiaomi redwood (POCO X5 Pro).
 *
 * The phone selects PM7325B and qcom,battery-charger over PMIC GLINK/ADSP, not
 * the local PM7250B/QG layout.  The resident UEFI contains the matching
 * Qualcomm charger drivers.  xnuloader owns that firmware context on core 0,
 * polls it, and publishes a read-only cache; XNU only consumes that cache.
 * Charger limits and JEITA protection therefore remain firmware-owned.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);

#define LOADER_BATTERY_MAGIC            0x2154544142574452ULL
#define LOADER_BATTERY_VERSION          1
#define LOADER_BATTERY_VALID            (1u << 0)
#define LOADER_BATTERY_PRESENT          (1u << 1)
#define LOADER_BATTERY_CHARGER_PRESENT  (1u << 2)
#define LOADER_BATTERY_VOLTAGE_VALID    (1u << 3)
#define LOADER_BATTERY_CHARGING         (1u << 4)
#define LOADER_BATTERY_SOC_ESTIMATED    (1u << 5)
#define LOADER_PAGE_SIZE                0x4000UL

struct loader_battery {
	uint64_t magic;
	uint32_t version, size;
	volatile uint32_t sequence;
	uint32_t flags;
	int32_t soc_percent, voltage_mv, current_ma, temperature_c;
	uint32_t charger_action, polls, failures, reserved;
};

static volatile struct loader_battery *shared_battery;
static int battery_soc_percent = -1, battery_voltage_mv = -1, battery_current_ma;
static int battery_temperature_c = -273, battery_present, battery_charger_present;
static int battery_charging, battery_soc_estimated, battery_charger_action = -1;
static uint64_t battery_updates, battery_failures;

/* for others in the kernel (the flashlight's thermal guard): -273 while it is not known */
int
hakios_battery_temperature(void)
{
	return battery_temperature_c;
}

SYSCTL_DECL(_kern_hakios);              /* the node is drivers/core/hakios.platform.c's: every driver hangs its sysctls there */
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_percent, 0, "battery state of charge, 0..100 percent, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_voltage_mv, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_voltage_mv, 0, "battery voltage in millivolts, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_current_ma, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_current_ma, 0, "battery current reported by Qualcomm firmware, in milliamps");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_temperature_c, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_temperature_c, 0, "battery temperature reported by Qualcomm firmware, in Celsius");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_present, 0, "1 if Qualcomm firmware reports a battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_present, 0, "1 if Qualcomm firmware reports an attached charger");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charging, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charging, 0, "1 while an attached charger is charging a non-full battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc_estimated, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_estimated, 0, "1 only when SOC had to be estimated from voltage");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_action, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_action, 0, "last Qualcomm charger action, for diagnostics");

static bool
battery_snapshot(struct loader_battery *out)
{
	uint32_t before, after;

	for (unsigned retry = 0; retry < 4; retry++) {
		before = shared_battery->sequence;
		if (before & 1) continue;
		__asm__ volatile ("dmb ishld" ::: "memory");
		memcpy(out, (const void *)(uintptr_t)shared_battery, sizeof(*out));
		__asm__ volatile ("dmb ishld" ::: "memory");
		after = shared_battery->sequence;
		if (before == after && !(after & 1)) return true;
	}
	return false;
}

static void
battery_poll(void)
{
	struct loader_battery sample;

	if (!battery_snapshot(&sample) || sample.magic != LOADER_BATTERY_MAGIC ||
	    sample.version != LOADER_BATTERY_VERSION || sample.size < sizeof(sample) ||
	    !(sample.flags & LOADER_BATTERY_VALID) || sample.soc_percent < 0 || sample.soc_percent > 100) {
		battery_failures++;
		return;
	}
	battery_soc_percent = sample.soc_percent;
	battery_voltage_mv = (sample.flags & LOADER_BATTERY_VOLTAGE_VALID) ? sample.voltage_mv : -1;
	battery_current_ma = sample.current_ma;
	battery_temperature_c = sample.temperature_c;
	battery_present = (sample.flags & LOADER_BATTERY_PRESENT) != 0;
	battery_charger_present = (sample.flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	battery_charging = (sample.flags & LOADER_BATTERY_CHARGING) != 0;
	battery_soc_estimated = (sample.flags & LOADER_BATTERY_SOC_ESTIMATED) != 0;
	battery_charger_action = (int)sample.charger_action;
	battery_updates++;
}

/*
 * What the audio DSP's battery manager says (drivers/audio/hakios.adsp.c, with adsp=1 unless battmgr=0):
 * the values that Android shows, from where Android takes them. They are kept here for the sysctls
 * and passed on to the power source that Darwin reads (drivers/power/hakios.battery.cpp).
 */
static int battery_full_uah, battery_design_uah, battery_cycles, battery_source_dsp;

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_full_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_full_uah, 0, "the battery's full charge as the fuel gauge has learnt it, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_design_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_design_uah, 0, "the battery's charge as designed, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_cycles, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_cycles, 0, "the battery's charge cycles (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_from_dsp, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_source_dsp, 0, "1 when the values come from the audio DSP's battery manager");

extern void HakiosBatteryReport(const void *state, unsigned size);     /* drivers/power/hakios.battery.cpp */

void
hakios_battery_report(const struct hakios_battery_state *b)
{
	/* (rounded in 64 bits: the DSP's value near INT32_MAX plus 50 would overflow an int, and a full battery would read 0%) */
	int percent = (int)(((int64_t)b->percent_hundredths + 50) / 100);

	battery_soc_percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	battery_voltage_mv = b->voltage_uv / 1000;
	battery_current_ma = b->current_ua / 1000;
	/* (in 64 bits for the same reason: an overflow here would make a hot battery read as cold) */
	battery_temperature_c = (int)(((int64_t)b->temperature_hundredths + 50) / 100);
	battery_present = b->present != 0;
	battery_charger_present = b->external != 0;
	battery_charging = b->status == 1;      /* POWER_SUPPLY_STATUS_CHARGING */
	battery_soc_estimated = 0;
	battery_charger_action = b->status;
	if (b->full_uah > 0) {
		battery_full_uah = b->full_uah;
	}
	if (b->design_uah > 0) {
		battery_design_uah = b->design_uah;
	}
	if (b->cycles > 0) {
		battery_cycles = b->cycles;
	}
	battery_source_dsp = 1;
	battery_updates++;
	HakiosBatteryReport(b, sizeof(*b));
}

static void
battery_thread(__unused void *parameter, __unused wait_result_t result)
{
	for (unsigned tick = 0;; tick++) {
		battery_poll();
		if (tick % 12 == 0) {
			printf("battery: SOC=%d%%%s, V=%d mV, I=%d mA, T=%d C, battery=%d charger=%d charging=%d "
			    "action=%d (%llu reads, %llu failed)\n", battery_soc_percent,
			    battery_soc_estimated ? " (voltage estimate)" : "", battery_voltage_mv,
			    battery_current_ma, battery_temperature_c, battery_present, battery_charger_present,
			    battery_charging, battery_charger_action, battery_updates, battery_failures);
		}
		delay_for_interval(5000, NSEC_PER_MSEC);
	}
}

void hakios_backlight_init(void);
void
hakios_battery_init(void)
{
	uint32_t enabled = 0;
	uint64_t shared_pa = 0;
	vm_offset_t page;
	thread_t thread;

	hakios_backlight_init();
	if (!PE_parse_boot_argn("battery", &enabled, sizeof(enabled)) || !enabled) return;
	if (!PE_parse_boot_argn("battery_shared_pa", &shared_pa, sizeof(shared_pa)) || shared_pa == 0) {
		printf("battery: xnuloader did not provide battery_shared_pa\n");
		return;
	}
	/* The cache must lie inside the one page that is mapped: an address near its end would be read past the mapping. */
	if ((shared_pa & (LOADER_PAGE_SIZE - 1)) + sizeof(struct loader_battery) > LOADER_PAGE_SIZE) {
		printf("battery: battery_shared_pa %#llx: the cache would cross the end of its page\n", shared_pa);
		return;
	}
	page = ml_io_map((vm_offset_t)(shared_pa & ~(LOADER_PAGE_SIZE - 1)), LOADER_PAGE_SIZE);
	shared_battery = (volatile struct loader_battery *)(page + (shared_pa & (LOADER_PAGE_SIZE - 1)));
	if (shared_battery->magic != LOADER_BATTERY_MAGIC || shared_battery->version != LOADER_BATTERY_VERSION ||
	    shared_battery->size < sizeof(struct loader_battery)) {
		printf("battery: bad xnuloader cache at %#llx (magic %#llx version %u size %u)\n", shared_pa,
		    shared_battery->magic, shared_battery->version, shared_battery->size);
		return;
	}
	printf("battery: Qualcomm UEFI cache at pa %#llx; polling every 5 seconds\n", shared_pa);
	if (kernel_thread_start(battery_thread, NULL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}

/* HakiOS f6255b62, board backlight for redwood */
/*
 * The panel's light, for any device: one driver; what differs between devices is the board's data
 * (board/board.h, from arch/arm64/boot/dts/NAME/board.dts), and the arithmetic is board/backlight_core.h
 * (tested on the host: workbench/backlight_test.c, and the driver itself: workbench/backlight_driver_test.c).
 *
 * What Darwin sees: the sysctls hw.backlight.* (any user may write the first four; the injected library
 * components/brightness/inject_brightness.c is who does, for the slider of Control Center and Settings and
 * for the switch of automatic brightness):
 *
 *   level      0 to 1000: the slider (Darwin's DisplayBrightness times 1000). Written while the brightness
 *              is automatic, it moves the automatic curve by the difference, as on an iPhone
 *   auto       0 or 1: automatic brightness (Darwin's DisplayBrightnessAuto)
 *   power      the display: 1 on, 0 off (the panel dark), 2 dimmed (at most level 150); written by
 *              components/brightness/inject_backlight.c from Darwin's display modes (the side button, the idle timer)
 *   lux        the ambient light in thousandths of a lux. Written: a reading of the "virtual" sensor
 *              (QEMU, tests, or user space with a sensor of its own); read: the light in use
 *   cap        the most it may show while the phone is hot (bsd/dev/board/thermal.c), 1000 otherwise
 *   shown      what is on the panel now, 0 to 1000 (it moves towards the level, see bl_step())
 *   raw        the last number the panel was given (backend dcs)
 *   offset     the user's move of the automatic curve
 *   backend    "dcs", "soft" or "none"; als: where the light readings come from
 *
 * A driver of a real light sensor reports with hakios_als_report(millilux, name).
 *
 * The backends:
 *
 *   dcs    MIPI DCS set_display_brightness (0x51) to a DSI panel, through a Qualcomm DSI controller
 *          (2.2 or later: SM7325, SM7350, SM8x50 ...) in its command FIFO -- the controller's "test
 *          pattern" store, which Linux's display driver uses where it may not use memory. The
 *          controller is the one the firmware set the panel going with; nothing of its setup is
 *          changed, only a command added. Every read and write is behind the same checks of clocks as
 *          the display scan (bsd/dev/board/adreno.c): the display block's power switch and the bus
 *          clock of its registers. A command that could not be sent is tried again a moment later;
 *          three in a row the controller does not report sent within 20 ms stop this backend for the
 *          run (but for one last try at the run's end, to leave the panel lit for the loader).
 *   soft   no panel to tell: the display driver (MiniIOMobileFramebuffer.cpp) darkens every pixel on
 *          its way to the panel, from a copy in memory, so a new level is shown at once even when no
 *          new frame comes. Works anywhere (QEMU); costs a copy of each frame.
 *   none   nothing (the default where nothing is known and backlight=0).
 *
 * Boot-args (each overrides the profile of the board, so another device can be tried without a new
 * kernel):
 *
 *   backlight=0        off (default): nothing touched, no sysctls answer anything but "none"
 *   backlight=1        the profile's backend, read only: the DSI controller's version and state logged
 *   backlight=2        the profile's backend in use
 *   bl_backend=dcs|soft|none
 *   bl_dsi=ADDRESS     the DSI controller's registers (physical)
 *   bl_min= bl_max=    the panel's numbers for the lowest and the highest brightness
 *   bl_bytes=1|2       how many bytes the panel's 0x51 takes; bl_le=1: least significant first
 *   bl_level=N         the level at boot (default 600)
 *   bl_auto=1          automatic brightness from the start
 *   bl_floor=N         backend soft: what is kept of a pixel at level 0, of 256 (default 24)
 *
 * Adding a device: backlight { } in its arch/arm64/boot/dts/NAME/board.dts -- the panel's
 * qcom,mdss-dsi-bl-min-level / -max-level, qcom,mdss-dsi-bl-inverted-dbv (MSB first), the panel's mode --
 * and in its SoC's file the DSI controller (mdss_dsi0 "dsi_ctrl") and the display clock controller's
 * offsets (Linux dispcc-*.c). `tools/boards.py new --dts` reads most of it from the device tree. Until
 * then the boot-args above do the same, and a board not described at all gets backend soft.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

/*
 * The arithmetic of the backlight (bsd/dev/board/backlight.c), apart from any hardware: what a level of
 * the brightness slider is on a panel, what the light around the phone asks for, how the light follows,
 * and the command that tells a DSI panel its brightness. Integers only (the kernel has no floating
 * point), no state, nothing of the kernel's: the same file is compiled by the host tests
 * (workbench/backlight_test.c), so what is tested there is what runs here.
 *
 * Units, everywhere below:
 *   level      0 to 1000, the slider's position (Darwin's DisplayBrightness, 0.0 to 1.0, times 1000). The
 *              slider is perceptual: equal steps look like equal steps, which on a panel whose light
 *              grows in proportion to the number it is given means a power of about 2.2 between the two
 *   raw        the number the panel is given (a DSI panel's DBV, for example 1 to 2047)
 *   millilux   the ambient light, in thousandths of a lux (0 to 100,000 lux and some)
 *   dim        0 to 256: how much of every pixel is kept when the light is made in software
 */
#ifndef _HAKIOS_BACKLIGHT_CORE_H
#define _HAKIOS_BACKLIGHT_CORE_H

#include <stdint.h>
#include <stdbool.h>

#define BL_LEVEL_MAX            1000
#define BL_Q16                  65536u

/* (i / 16) ^ 2.2 in 65536ths, i = 0 to 16 */
static const uint32_t bl_gamma_table[17] = {
	0, 147, 676, 1648, 3104, 5072, 7574, 10632, 14263, 18482, 23303, 28739, 34802, 41503, 48853, 56860, 65535,
};

/* A level as a fraction of the panel's whole light, in 65536ths (0 to 65535): level ^ 2.2. */
static inline uint32_t
bl_light_q16(uint32_t level)
{
	uint32_t at, i, part;

	if (level >= BL_LEVEL_MAX) {
		return bl_gamma_table[16];
	}
	at = level * 16 * 256 / BL_LEVEL_MAX;           /* where the level falls in the table, in 256ths of a step */
	i = at >> 8;
	part = at & 255;
	return bl_gamma_table[i] + (uint32_t)(((uint64_t)(bl_gamma_table[i + 1] - bl_gamma_table[i]) * part) >> 8);
}

/*
 * The number for the panel: its least at level 0 (Darwin's lowest brightness is dim, not dark), its most
 * at 1000, and the light in between growing as the eye expects it to.
 */
static inline uint32_t
bl_level_to_raw(uint32_t level, uint32_t raw_min, uint32_t raw_max)
{
	if (raw_max <= raw_min) {
		return raw_min;
	}
	return raw_min + (uint32_t)(((uint64_t)(raw_max - raw_min) * bl_light_q16(level) + 32767) / 65535);
}

/*
 * The light made in software, by darkening every pixel (a machine with no way to change its panel's
 * light: QEMU, or a panel not yet known): 256 keeps a pixel as it is. `floor` (0 to 256) is what is
 * kept at level 0, so that the lowest brightness is still readable.
 */
static inline uint32_t
bl_level_to_dim(uint32_t level, uint32_t floor)
{
	if (floor > 256) {
		floor = 256;
	}
	return floor + (uint32_t)(((uint64_t)(256 - floor) * bl_light_q16(level) + 32767) / 65535);
}

/* A pixel (four 8-bit channels in a word) darkened: each channel times dim / 256. */
static inline uint32_t
bl_dim_pixel(uint32_t pixel, uint32_t dim)
{
	uint32_t rb = ((pixel & 0x00ff00ffu) * dim >> 8) & 0x00ff00ffu;
	uint32_t ga = (((pixel >> 8) & 0x00ff00ffu) * dim) & 0xff00ff00u;

	return rb | ga;
}

/*
 * log2(1 + millilux / 1000), in 256ths (0 for darkness, about 4250 for 100,000 lux): the eye
 * goes by ratios of light, so the curve below is laid out on this.
 */
static inline uint32_t
bl_log2_lux_q8(uint32_t millilux)
{
	uint64_t x = (uint64_t)millilux + 1000;         /* 1 + lux, in thousandths */
	uint32_t whole = 0, frac;

	/* the whole part, from the highest bit of x / 1000 */
	while ((x >> 1) >= 1000) {
		x >>= 1;
		whole++;
	}
	/* now 1000 <= x < 2000: the rest, log2(x / 1000), by the curve log2(1 + t) ~ t (1.4 - 0.4 t) */
	{
		uint32_t t = (uint32_t)((x - 1000) * 256 / 1000);       /* 0 to 255 */

		frac = (t * (358 - (t * 102 >> 8))) >> 8;               /* 358 = 1.4 * 256, 102 = 0.4 * 256 */
		frac = frac > 255 ? 255 : frac;
	}
	return whole * 256 + frac;
}

/*
 * The light around the phone and the level it asks for. A curve of the usual shape (dark room: dim,
 * office: half, daylight: full), on log2(1 + lux); between its points straight lines.
 */
struct bl_point {
	uint32_t lux;
	uint32_t level;
};

static const struct bl_point bl_auto_curve[] = {
	{ 0, 60 }, { 2, 130 }, { 10, 220 }, { 30, 310 }, { 100, 410 }, { 300, 530 }, { 1000, 670 }, { 3000, 810 },
	{ 10000, 930 }, { 30000, 1000 },
};
#define BL_AUTO_POINTS          (sizeof(bl_auto_curve) / sizeof(bl_auto_curve[0]))

static inline uint32_t
bl_auto_level(uint32_t millilux)
{
	uint32_t at = bl_log2_lux_q8(millilux);

	for (unsigned i = 0; i + 1 < BL_AUTO_POINTS; i++) {
		uint32_t x0 = bl_log2_lux_q8(bl_auto_curve[i].lux * 1000), x1 = bl_log2_lux_q8(bl_auto_curve[i + 1].lux * 1000);
		uint32_t y0 = bl_auto_curve[i].level, y1 = bl_auto_curve[i + 1].level;

		if (at <= x1) {
			if (at <= x0 || x1 == x0) {
				return y0;
			}
			return y0 + (uint32_t)((uint64_t)(y1 - y0) * (at - x0) / (x1 - x0));
		}
	}
	return bl_auto_curve[BL_AUTO_POINTS - 1].level;
}

/* the curve moved by the user's own preference (the slider moved while the brightness is automatic) */
static inline uint32_t
bl_auto_target(uint32_t millilux, int32_t offset)
{
	int32_t level = (int32_t)bl_auto_level(millilux) + offset;

	return level < 0 ? 0 : level > BL_LEVEL_MAX ? BL_LEVEL_MAX : (uint32_t)level;
}

/*
 * Has the light changed enough to follow it? Not for every flicker: a change of more than about a
 * fifth (a quarter of a stop: 64 / 256) either way.
 */
#define BL_LUX_HYSTERESIS_Q8    64

static inline bool
bl_lux_moved(uint32_t millilux, uint32_t reference_millilux)
{
	uint32_t a = bl_log2_lux_q8(millilux), b = bl_log2_lux_q8(reference_millilux);

	return (a > b ? a - b : b - a) > BL_LUX_HYSTERESIS_Q8;
}

/*
 * One step of the light towards where it should be, `now` and `target` in 1024ths of a level: a
 * fraction of the way each step, quicker brightening than darkening (the eye minds a screen too
 * dark in a bright place more than the other way round), and at least an eighth of a level so that
 * the last of the way does not take long. At 20 steps a second, brightening is mostly done within
 * about a second, darkening within some four.
 */
#define BL_STEP_UP_DIV          4
#define BL_STEP_DOWN_DIV        16
#define BL_STEP_MIN             128

static inline uint32_t
bl_step(uint32_t now, uint32_t target)
{
	uint32_t move;

	if (now < target) {
		move = (target - now) / BL_STEP_UP_DIV;
		move = move < BL_STEP_MIN ? BL_STEP_MIN : move;
		return target - now < move ? target : now + move;
	}
	if (now > target) {
		move = (now - target) / BL_STEP_DOWN_DIV;
		move = move < BL_STEP_MIN ? BL_STEP_MIN : move;
		return now - target < move ? target : now - move;
	}
	return now;
}

/*
 * MIPI DCS set_display_brightness (0x51) as a Qualcomm DSI controller (2.2 and later) takes a command
 * in its FIFO: 32-bit words, of which the first is the packet's header in the controller's order
 * (two data bytes or the word count, then the data identifier, then the controller's own flags:
 * bit 7 the last command, bit 6 a long packet), then the payload padded with 0xff to a whole word,
 * and an even number of words (a zero word added: "the hardware requires it").
 *
 *   bytes = 1  short write with one parameter (DT 0x15): 0x51 v
 *   bytes = 2  long write (DT 0x39) of three bytes: 0x51 then the value most significant byte first,
 *              or least significant first with `little_endian` (the panels of both phones here are the
 *              first kind: "qcom,mdss-dsi-bl-inverted-dbv" in their device trees)
 *
 * Returns the number of words to put in the FIFO (`words`, at most 4), 0 if asked for something else;
 * `*length` is the command's length in bytes for DSI_DMA_CMD_LENGTH (the padding to a whole word in,
 * the extra word not).
 */
#define DCS_SET_DISPLAY_BRIGHTNESS      0x51
#define DSI_DT_DCS_SHORT_WRITE_1        0x15
#define DSI_DT_DCS_LONG_WRITE           0x39
#define DSI_CMD_LAST                    0x80
#define DSI_CMD_LONG                    0x40

static inline unsigned
bl_dcs_brightness_words(uint32_t raw, unsigned bytes, bool little_endian, unsigned channel, uint32_t words[4],
    uint32_t *length_out)
{
	uint8_t b[16];
	unsigned length, n;

	for (unsigned i = 0; i < sizeof(b); i++) {
		b[i] = 0xff;
	}
	channel &= 3;
	if (bytes == 1) {
		b[0] = DCS_SET_DISPLAY_BRIGHTNESS;
		b[1] = (uint8_t)(raw > 0xff ? 0xff : raw);
		b[2] = (uint8_t)(channel << 6 | DSI_DT_DCS_SHORT_WRITE_1);
		b[3] = DSI_CMD_LAST;
		length = 4;
	} else if (bytes == 2) {
		raw = raw > 0xffff ? 0xffff : raw;
		b[0] = 3;                       /* word count, low byte */
		b[1] = 0;                       /* ... high byte */
		b[2] = (uint8_t)(channel << 6 | DSI_DT_DCS_LONG_WRITE);
		b[3] = DSI_CMD_LAST | DSI_CMD_LONG;
		b[4] = DCS_SET_DISPLAY_BRIGHTNESS;
		b[5] = (uint8_t)(little_endian ? raw & 0xff : raw >> 8);
		b[6] = (uint8_t)(little_endian ? raw >> 8 : raw & 0xff);
		length = 7;                     /* padded with 0xff to 8 */
	} else {
		return 0;
	}
	n = (length + 3) / 4;
	*length_out = n * 4;
	for (unsigned i = 0; i < n; i++) {
		words[i] = (uint32_t)b[4 * i] | (uint32_t)b[4 * i + 1] << 8 | (uint32_t)b[4 * i + 2] << 16 | (uint32_t)b[4 * i + 3] << 24;
	}
	if (n & 1) {
		words[n++] = 0;
	}
	return n;
}

#endif /* _HAKIOS_BACKLIGHT_CORE_H */

#define say printf
/* ---- what differs between devices ----------------------------------------------------------------- */

enum bl_backend { BL_NONE, BL_DCS, BL_SOFT };
static const char *const bl_backend_names[] = { "none", "dcs", "soft" };

/*
 * What is used: the board's values (board/board.h: arch/arm64/boot/dts/NAME/board.dts backlight { }, and its SoC's
 * clocks { } and display { }) with the boot-args over them.
 */
struct bl_profile {
	const char *board;              /* /chosen darwin-board */
	enum bl_backend backend;
	/* backend dcs */
	uint32_t dsi;                   /* the DSI controller's registers (dt: mdss_dsi0 "dsi_ctrl") */
	uint32_t raw_min, raw_max;      /* the panel's numbers: qcom,mdss-dsi-bl-min-level, -max-level (without HBM) */
	uint32_t raw_restore;           /* what the panel is left at for the loader (qcom,mdss-brightness-init-level) */
	uint8_t bytes;                  /* 0x51 takes 1 or 2 bytes */
	bool little_endian;             /* (2 bytes) least significant first: no qcom,mdss-dsi-bl-inverted-dbv */
	bool video_mode;                /* a video-mode panel: commands go between frames */
	/* the clocks the DSI controller's registers need (the same chain as the display scan) */
	uint32_t gcc, gcc_disp_ahb_cbcr;
	uint32_t dispcc, dispcc_core_gdscr, dispcc_ahb_cbcr;
};

/* the profile in use: the board's, with the boot-args over it */
static struct bl_profile profile;
static uint32_t mode;                   /* backlight=: 0 off, 1 look only, 2 in use */
static bool chosen;
/* (the display driver asks, from its own thread, while the drivers are started: the second to ask waits for the first's answer) */
static LCK_GRP_DECLARE(bl_lock_group, "backlight");
static LCK_MTX_DECLARE(bl_choose_lock, &bl_lock_group);

static void
bl_choose(void)
{
	/* sm7325-device/board.dts and soc.dtsi, video-mode redwood only. */
	char backend[8];
	uint32_t value;

	lck_mtx_lock(&bl_choose_lock);
	if (chosen) {
		lck_mtx_unlock(&bl_choose_lock);
		return;
	}
	bzero(&profile, sizeof(profile));
	profile = (struct bl_profile){ .board="redwood", .backend=BL_DCS,
        .dsi=0x0ae94000, .raw_min=8, .raw_max=2047, .raw_restore=307, .bytes=2,
        .little_endian=false, .video_mode=true, .gcc=0x00100000, .gcc_disp_ahb_cbcr=0x27004,
        .dispcc=0x0af00000, .dispcc_core_gdscr=0x1004, .dispcc_ahb_cbcr=0x1050 };
    if (!PE_parse_boot_argn("backlight", &mode, sizeof(mode))) {
		mode = 0;
	}
	mode = mode > 2 ? 2 : mode;
	if (PE_parse_boot_argn("bl_backend", backend, sizeof(backend))) {
		profile.backend = strcmp(backend, "dcs") == 0 ? BL_DCS : strcmp(backend, "soft") == 0 ? BL_SOFT : BL_NONE;
	}
	if (PE_parse_boot_argn("bl_dsi", &value, sizeof(value))) {
		profile.dsi = value;
	}
	if (PE_parse_boot_argn("bl_min", &value, sizeof(value))) {
		profile.raw_min = value;
	}
	if (PE_parse_boot_argn("bl_max", &value, sizeof(value))) {
		profile.raw_max = value;
	}
	if (PE_parse_boot_argn("bl_bytes", &value, sizeof(value))) {
		profile.bytes = (uint8_t)value;
	}
	if (PE_parse_boot_argn("bl_le", &value, sizeof(value))) {
		profile.little_endian = value != 0;
	}
	if (mode == 0) {
		profile.backend = BL_NONE;
	}
	/*
	 * A lowest number of 0 would make the slider's lowest a black panel (Darwin's lowest brightness is dim,
	 * not dark: dark is the display off); one byte holds no more than 255.
	 */
	if (profile.backend == BL_DCS && (profile.dsi == 0 || profile.dispcc == 0 || profile.gcc == 0 ||
	    profile.raw_min == 0 || profile.raw_max <= profile.raw_min || (profile.bytes != 1 && profile.bytes != 2) ||
	    (profile.bytes == 1 && profile.raw_max > 0xff))) {
		say("backlight: %s: no complete DCS profile (DSI %#x, %u to %u, %u bytes): nothing done\n", profile.board,
		    profile.dsi, profile.raw_min, profile.raw_max, profile.bytes);
		profile.backend = BL_NONE;
	}
	chosen = true;                  /* (last: whoever finds it set finds the profile filled) */
	lck_mtx_unlock(&bl_choose_lock);
}

/* ---- state ------------------------------------------------------------------------------------- */

static volatile uint32_t user_level = 600;      /* the slider */
static volatile uint32_t automatic;             /* automatic brightness */
static volatile uint32_t power = 1;             /* the display: 0 off, 1 on, 2 dimmed (hw.backlight.power) */
static volatile uint32_t thermal_cap = BL_LEVEL_MAX;    /* the most the panel may show while the phone is hot */
static volatile int32_t auto_offset;            /* the user's move of the curve */
static volatile uint32_t ambient_mlx = 300000;  /* the light around, thousandths of a lux (an office until told) */
static const char *ambient_source = "virtual";
static volatile uint32_t shown_level;           /* on the panel now, 0 to 1000 */
static volatile uint32_t shown_raw;
static volatile uint32_t soft_dim = 256;        /* backend soft: what the display driver keeps of a pixel */
static uint32_t soft_floor = 24;
static bool broken;                             /* backend dcs: something went wrong, nothing more is written */
static uint32_t unsent;                         /* backend dcs: commands not sent in time, one after another */
static bool error_said;                         /* backend dcs: the controller's error said, for the commands since */
static int poke;                                /* the thread's wait channel */
static void (*soft_redraw)(void);

static volatile uint32_t pokes;                 /* how many times it was poked: what a turn of the thread read may be older */

static void
bl_poke(void)
{
	pokes++;
	thread_wakeup(&poke);
}

/* ---- backend dcs: a Qualcomm DSI controller (dsi_ctrl_reg.h, dsi_ctrl_hw_cmn.c of Linux's SDE driver) --- */

#define DSI_HW_VERSION                  0x000
#define DSI_CTRL                        0x004
#define   DSI_CTRL_ENABLE               (1u << 0)
#define   DSI_CTRL_VIDEO_MODE           (1u << 1)
#define   DSI_CTRL_CMD_MODE             (1u << 2)
#define DSI_STATUS                      0x008
#define   DSI_STATUS_CMD_MDP_BUSY       (1u << 2)
#define DSI_COMMAND_MODE_DMA_CTRL       0x03c
#define   DMA_CTRL_EMBEDDED             (1u << 28)
#define   DMA_CTRL_LOW_POWER            (1u << 26)
#define   DMA_CTRL_BROADCAST            (3u << 30)
#define DSI_DMA_CMD_LENGTH              0x04c
#define DSI_CMD_MODE_DMA_SW_TRIGGER     0x090
#define DSI_INT_CTRL                    0x110
#define   INT_CMD_DMA_DONE              (1u << 0)
#define   INT_VIDEO_DONE                (1u << 16)
#define   INT_ERROR                     (1u << 24)
/* the status bits of INT_CTRL (written 1: cleared); the others enable interrupts and are kept as they are */
#define   INT_STATUS_BITS               (0x1u | 0x100u | 0x400u | 0x1000u | 0x4000u | 0x10000u | 0x100000u | \
	                                 0x1000000u | 0x10000000u | 0x40000000u)
#define DSI_TEST_PATTERN_GEN_CTRL       0x15c
#define   TPG_CMD_DMA_FIFO              ((1u << 1) | (1u << 2) | (3u << 16))   /* TPG on, its DMA FIFO, our pattern */
#define DSI_TEST_PATTERN_GEN_CMD_DMA_INIT_VAL 0x17c
#define DSI_TPG_DMA_FIFO_RESET          0x1ec
#define DSI_SIZE                        0x400

#define CBCR_ENABLE                     (1u << 0)
#define CBCR_OFF                        (1u << 31)
#define GDSC_POWER_ON                   (1u << 31)

static vm_offset_t dsi, gcc, dispcc;

/* (each write has reached the controller before the next line runs: a command follows its payload) */
#define HAKIOS_MMIO_SYNC
static inline uint32_t rd(vm_offset_t p) { return *(volatile uint32_t *)p; }
static inline void wr(vm_offset_t p, uint32_t v) {
    *(volatile uint32_t *)p = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline uint64_t now_us(void) {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns/1000;
}

/*
 * May the DSI controller's registers be touched now? The display block powered, the bus clock of its
 * registers running. With MAY_ENABLE (level 2, and every command) a clock the firmware left off is
 * turned on, as the display scan does (the same two writes, and only those), and GCC's put back as it
 * was found when the display block turns out to be powered down after all. Without it (level 1, which
 * only looks) nothing is written: a clock that is off is an answer, and no register behind it is read.
 * Every command looks again: whoever else might take the clock away.
 */
static bool
dsi_reachable(bool may_enable)
{
	uint32_t clock, found;

	if (gcc == 0 || dispcc == 0 || dsi == 0) {
		return false;
	}
	found = rd(gcc + profile.gcc_disp_ahb_cbcr);
	if (!(found & CBCR_ENABLE)) {
		if (!may_enable) {
			return false;
		}
		wr(gcc + profile.gcc_disp_ahb_cbcr, found | CBCR_ENABLE);
		delay(10000);
		if (!(rd(gcc + profile.gcc_disp_ahb_cbcr) & CBCR_ENABLE)) {
			wr(gcc + profile.gcc_disp_ahb_cbcr, found);
			return false;
		}
	}
	/* (read through the clock just made sure of: the display clock controller's registers need it) */
	if (!(rd(dispcc + profile.dispcc_core_gdscr) & GDSC_POWER_ON)) {
		if (!(found & CBCR_ENABLE)) {
			wr(gcc + profile.gcc_disp_ahb_cbcr, found);
		}
		return false;
	}
	clock = rd(dispcc + profile.dispcc_ahb_cbcr);
	if (clock & CBCR_OFF) {
		if (!may_enable) {
			return false;
		}
		wr(dispcc + profile.dispcc_ahb_cbcr, clock | CBCR_ENABLE);
		delay(10000);
		if (rd(dispcc + profile.dispcc_ahb_cbcr) & CBCR_OFF) {
			/* (both back as found: this one while GCC's still lets its register be written) */
			wr(dispcc + profile.dispcc_ahb_cbcr, clock);
			if (!(found & CBCR_ENABLE)) {
				wr(gcc + profile.gcc_disp_ahb_cbcr, found);
			}
			return false;
		}
	}
	return true;
}

static bool
dcs_start(void)
{
	uint32_t version, control;

	gcc = ml_io_map(profile.gcc, 0x80000);
	dispcc = ml_io_map(profile.dispcc, 0x4000);
	dsi = ml_io_map(profile.dsi, DSI_SIZE);
	if (!dsi_reachable(mode >= 2)) {
		say("backlight: dcs: the display block is off or its registers have no clock%s: nothing done\n",
		    mode >= 2 ? "" : " (backlight=1 turns none on)");
		return false;
	}
	version = rd(dsi + DSI_HW_VERSION);
	control = rd(dsi + DSI_CTRL);
	say("backlight: dcs: DSI controller at %#x: version %u.%u (%#x), ctrl %#x (%s%s%s), status %#x, dma ctrl %#x, int %#x\n",
	    profile.dsi, version >> 28, version >> 16 & 0xfff, version, control, control & DSI_CTRL_ENABLE ? "on" : "OFF",
	    control & DSI_CTRL_VIDEO_MODE ? ", video" : "", control & DSI_CTRL_CMD_MODE ? ", command" : "", rd(dsi + DSI_STATUS),
	    rd(dsi + DSI_COMMAND_MODE_DMA_CTRL), rd(dsi + DSI_INT_CTRL));
	if (version >> 28 != 2 || (version >> 16 & 0xfff) < 2) {
		say("backlight: dcs: not a DSI controller of 2.2 or later (no command FIFO): nothing done\n");
		return false;
	}
	if (!(control & DSI_CTRL_ENABLE)) {
		say("backlight: dcs: the controller is off (the firmware did not leave the panel lit through it): nothing done\n");
		return false;
	}
	if (((control & DSI_CTRL_VIDEO_MODE) != 0) != profile.video_mode) {
		say("backlight: dcs: the controller runs a %s-mode panel, the profile says %s mode: going by the controller\n",
		    control & DSI_CTRL_VIDEO_MODE ? "video" : "command", profile.video_mode ? "video" : "command");
		profile.video_mode = (control & DSI_CTRL_VIDEO_MODE) != 0;
	}
	return true;
}

/* commands not sent in time, one after another, that stop the backend for the run */
#define DCS_UNSENT_MAX                  3

/* wait until `bit` of INT_CTRL is set, at most `us` microseconds */
static bool
int_wait(uint32_t bit, uint64_t us)
{
	uint64_t until = now_us() + us;

	while (!(rd(dsi + DSI_INT_CTRL) & bit)) {
		if (now_us() > until) {
			return false;
		}
		delay(20);
	}
	return true;
}

static void
int_clear(uint32_t bits)
{
	wr(dsi + DSI_INT_CTRL, (rd(dsi + DSI_INT_CTRL) & ~INT_STATUS_BITS) | bits);
}

/*
 * The DMA control and command mode as the firmware left them, taken once: a send cut off half way (the other cores stopped
 * at the run's end while this one was in dcs_send()) leaves them changed, and the next send -- the run's end's own -- is not
 * to take that for what was found and put it back so.
 */
static bool found_known, found_cmd_mode;
static uint32_t found_dma_control;

static bool
dcs_send(uint32_t raw)
{
	uint32_t words[4], length = 0, control, dma_control;
	unsigned n = bl_dcs_brightness_words(raw, profile.bytes, profile.little_endian, 0, words, &length);
	bool sent, error;
	uint64_t began = now_us();

	/* (`broken' is the caller's to look at: the run's end tries once more even so) */
	if (n == 0 || !dsi_reachable(true)) {
		return false;
	}
	control = rd(dsi + DSI_CTRL);
	if (!(control & DSI_CTRL_ENABLE)) {
		say("backlight: dcs: the controller has been switched off: no more commands this run\n");
		broken = true;
		return false;
	}
	if (profile.video_mode) {
		/* between two frames: the end of one, then the command in the blanking after it */
		int_clear(INT_VIDEO_DONE);
		(void)int_wait(INT_VIDEO_DONE, 40000);
	} else {
		/* not while a frame is on its way to a command-mode panel (about half of every frame) */
		uint64_t until = now_us() + 20000;

		while ((rd(dsi + DSI_STATUS) & DSI_STATUS_CMD_MDP_BUSY) && now_us() < until) {
			delay(50);
		}
	}
	if (!found_known) {
		found_dma_control = rd(dsi + DSI_COMMAND_MODE_DMA_CTRL);
		found_cmd_mode = (control & DSI_CTRL_CMD_MODE) != 0;
		found_known = true;
	}
	if (!found_cmd_mode) {
		wr(dsi + DSI_CTRL, control | DSI_CTRL_CMD_MODE);       /* (Linux's driver does the same for a video panel) */
	}
	/*
	 * The error bit too: it stays set until it is cleared, and one the firmware left (or a command of
	 * long ago) would otherwise be taken for this command's.
	 */
	int_clear(INT_CMD_DMA_DONE | INT_ERROR);
	/* (an empty FIFO to begin with: a send cut off half way may have left words of its own in it) */
	wr(dsi + DSI_TEST_PATTERN_GEN_CTRL, 0);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 1);
	delay(1);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 0);
	/* the command into the FIFO, then the length, embedded mode, high speed, this controller alone, and go */
	wr(dsi + DSI_TEST_PATTERN_GEN_CTRL, TPG_CMD_DMA_FIFO);
	for (unsigned i = 0; i < n; i++) {
		wr(dsi + DSI_TEST_PATTERN_GEN_CMD_DMA_INIT_VAL, words[i]);
	}
	dma_control = found_dma_control;
	wr(dsi + DSI_COMMAND_MODE_DMA_CTRL, (dma_control & ~(DMA_CTRL_BROADCAST | DMA_CTRL_LOW_POWER)) | DMA_CTRL_EMBEDDED);
	wr(dsi + DSI_DMA_CMD_LENGTH, length);
	wr(dsi + DSI_CMD_MODE_DMA_SW_TRIGGER, 1);
	sent = int_wait(INT_CMD_DMA_DONE, 20000);
	/* the FIFO emptied and the pattern generator off, as after every command of Linux's */
	wr(dsi + DSI_TEST_PATTERN_GEN_CTRL, 0);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 1);
	delay(1);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 0);
	wr(dsi + DSI_COMMAND_MODE_DMA_CTRL, dma_control);
	if (!found_cmd_mode) {
		wr(dsi + DSI_CTRL, rd(dsi + DSI_CTRL) & ~DSI_CTRL_CMD_MODE);
	}
	int_clear(INT_CMD_DMA_DONE);
	if (!sent) {
		/* (one may be lost to a moment's trouble; more in a row and the controller is not listening) */
		broken = broken || ++unsent >= DCS_UNSENT_MAX;
		say("backlight: dcs: brightness %u NOT SENT in 20 ms (int %#x, status %#x)%s\n", raw, rd(dsi + DSI_INT_CTRL),
		    rd(dsi + DSI_STATUS), broken ? ": no more commands this run" : "");
		return false;
	}
	unsent = 0;
	/* said once, not again for every command after it while the controller keeps saying it */
	error = (rd(dsi + DSI_INT_CTRL) & INT_ERROR) != 0;
	if (error && !error_said) {
		say("backlight: dcs: the controller reports an error after brightness %u (int %#x)\n", raw, rd(dsi + DSI_INT_CTRL));
	}
	error_said = error;
	(void)began;
	return true;
}

/* ---- the light, followed ------------------------------------------------------------------------- */

/* the light at `level': false when the panel could not be told (then it is to be tried again) */
static bool
apply(uint32_t level)
{
	shown_level = level;
	switch (profile.backend) {
	case BL_DCS: {
		uint32_t raw = bl_level_to_raw(level, profile.raw_min, profile.raw_max);

		if (raw == shown_raw) {
			break;
		}
		if (broken || !dcs_send(raw)) {
			return false;
		}
		shown_raw = raw;
		break;
	}
	case BL_SOFT: {
		uint32_t dim = bl_level_to_dim(level, soft_floor);

		if (dim != soft_dim) {
			soft_dim = dim;
			if (soft_redraw != NULL) {
				soft_redraw();
			}
		}
		break;
	}
	default:
		break;
	}
	return true;
}

/*
 * The display off: the panel dark (a DSI panel at brightness 0: black, and back at once; the software light:
 * every pixel black). Not the panel's display-off command, which would need its power-on sequence again.
 * False, as apply()'s, when the panel could not be told.
 */
static bool
apply_dark(void)
{
	shown_level = 0;
	switch (profile.backend) {
	case BL_DCS:
		if (shown_raw == 0) {
			break;
		}
		if (broken || !dcs_send(0)) {
			return false;
		}
		shown_raw = 0;
		break;
	case BL_SOFT:
		if (soft_dim != 0) {
			soft_dim = 0;
			if (soft_redraw != NULL) {
				soft_redraw();
			}
		}
		break;
	default:
		break;
	}
	return true;
}

/* dimmed (the idle timer's first step, or Darwin's dimmed display mode): at most this */
#define BL_DIMMED_MAX   150

#define TICK_MS         50

static void
bl_thread(__unused void *argument, __unused wait_result_t result)
{
	uint32_t now = user_level << 10;        /* in 1024ths of a level */
	uint32_t reference_mlx = ambient_mlx, target = automatic ? bl_auto_target(ambient_mlx, auto_offset) : user_level;
	bool dark = false;
	bool behind = !apply(user_level);       /* the panel not told what `now' is: to be tried again */

	for (;;) {
		/*
		 * What the sysctls and the other drivers set, each read once a turn: one that changes in the
		 * middle of a turn is not seen as two different things in it (the change pokes the thread,
		 * and the next turn sees it).
		 */
		uint32_t seen = pokes, on = power, cap = thermal_cap, lux = ambient_mlx, goal, want;
		bool by_hand = automatic == 0;

		want = by_hand ? user_level : bl_auto_target(lux, auto_offset);
		if (on == 0) {
			/* dark once the panel was told; until then tried again every tick (no use once broken) */
			if (!dark) {
				dark = apply_dark();
			}
			behind = true;                  /* lit again at once, where it was, when it is switched on */
			if (dark || broken) {
				assert_wait(&poke, THREAD_UNINT);
			} else {
				assert_wait_timeout(&poke, THREAD_UNINT, TICK_MS, NSEC_PER_MSEC);
			}
			if (pokes != seen) {
				clear_wait(current_thread(), THREAD_AWAKENED);  /* (as at the loop's end: poked since `power' was read) */
				continue;
			}
			thread_block(THREAD_CONTINUE_NULL);
			continue;
		}
		dark = false;

		if (by_hand) {
			target = want;
		} else if (bl_lux_moved(lux, reference_mlx) || (want > target ? want - target : target - want) > 20) {
			/* a real change of the light (not a flicker), or the user's own move of the curve */
			reference_mlx = lux;
			target = want;
		}
		goal = on == 2 && target > BL_DIMMED_MAX ? BL_DIMMED_MAX : target;
		goal = goal > cap ? cap : goal;
		if (now != goal << 10) {
			/* by hand: there in a fifth of a second; automatic: bl_step()'s pace */
			now = by_hand ? (now < goal << 10 ? now + ((goal << 10) - now + 3) / 4 :
			    now - (now - (goal << 10) + 3) / 4) : bl_step(now, goal << 10);
			behind = true;
		}
		if (behind) {
			behind = !apply((now + 512) >> 10);
		}
		/* asleep until poked only with nothing more to do: a send that failed is tried again at the next tick */
		if (now == goal << 10 && by_hand && (!behind || broken)) {
			assert_wait(&poke, THREAD_UNINT);
		} else {
			assert_wait_timeout(&poke, THREAD_UNINT, TICK_MS, NSEC_PER_MSEC);
		}
		/*
		 * A poke that came after this turn read what it acted on and before the wait above was
		 * declared has woken nobody: without this look the thread would sleep on what it no longer
		 * knows to be true -- for good, where it waits without a time.
		 */
		if (pokes != seen) {
			clear_wait(current_thread(), THREAD_AWAKENED);
			continue;
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
}

/* ---- for other parts of the kernel -------------------------------------------------------------- */

/* the display driver: is the light made in software (then it keeps a copy of the frame to darken) */
bool
hakios_backlight_soft(void)
{
	bl_choose();
	return profile.backend == BL_SOFT;
}

/* ... how much of a pixel to keep (256: all), and whom to tell when that changes */
uint32_t
hakios_backlight_dim(void)
{
	return soft_dim;
}

void
hakios_backlight_set_redraw(void (*redraw)(void))
{
	soft_redraw = redraw;
}

/* the thermal limiter (bsd/dev/board/thermal.c): the most the panel may show, 0 to 1000 */
void
hakios_backlight_set_cap(uint32_t level)
{
	level = level > BL_LEVEL_MAX ? BL_LEVEL_MAX : level;
	if (level != thermal_cap) {
		thermal_cap = level;
		bl_poke();
	}
}

/* a light sensor's reading */
void
hakios_als_report(uint32_t millilux, const char *source)
{
	ambient_mlx = millilux;
	ambient_source = source;
	if (automatic) {
		bl_poke();
	}
}

/* ---- sysctl hw.backlight ------------------------------------------------------------------------ */

SYSCTL_NODE(_hw, OID_AUTO, backlight, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "the panel's light");

static int
sysctl_level SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg2)
	uint32_t value = *(volatile uint32_t *)arg1;
	int changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);

	if (error != 0 || !changed) {
		return error;
	}
	if (arg1 == &user_level) {
		value = value > BL_LEVEL_MAX ? BL_LEVEL_MAX : value;
		user_level = value;
		if (automatic) {
			/* by hand while automatic: the curve moves by the difference */
			auto_offset = (int32_t)value - (int32_t)bl_auto_level(ambient_mlx);
		}
	} else if (arg1 == &automatic) {
		value = value != 0;
		if (value != automatic) {
			auto_offset = 0;
		}
		automatic = value;
	} else if (arg1 == &power) {
		power = value > 2 ? 1 : value;
	} else if (arg1 == &ambient_mlx) {
		ambient_mlx = value;
		ambient_source = "virtual";
	}
	bl_poke();
	return 0;
}

SYSCTL_PROC(_hw_backlight, OID_AUTO, level, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &user_level), 0, sysctl_level, "IU", "the slider, 0 to 1000");
SYSCTL_PROC(_hw_backlight, OID_AUTO, auto, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &automatic), 0, sysctl_level, "IU", "automatic brightness");
SYSCTL_PROC(_hw_backlight, OID_AUTO, power, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &power), 0, sysctl_level, "IU", "the display: 0 off, 1 on, 2 dimmed");
SYSCTL_PROC(_hw_backlight, OID_AUTO, lux, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &ambient_mlx), 0, sysctl_level, "IU", "ambient light, thousandths of a lux");
SYSCTL_UINT(_hw_backlight, OID_AUTO, shown, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &shown_level), 0,
    "on the panel now, 0 to 1000");
SYSCTL_UINT(_hw_backlight, OID_AUTO, raw, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &shown_raw), 0,
    "the panel's number");
SYSCTL_UINT(_hw_backlight, OID_AUTO, cap, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &thermal_cap), 0,
    "the most the panel may show while the phone is hot");
SYSCTL_INT(_hw_backlight, OID_AUTO, offset, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int32_t *, &auto_offset), 0,
    "the user's move of the automatic curve");

static int
sysctl_names SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	const char *name = arg2 == 0 ? bl_backend_names[profile.backend] : ambient_source;

	return SYSCTL_OUT(req, name, strlen(name) + 1);
}

SYSCTL_PROC(_hw_backlight, OID_AUTO, backend, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, sysctl_names, "A",
    "dcs, soft or none");
SYSCTL_PROC(_hw_backlight, OID_AUTO, als, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 1, sysctl_names, "A",
    "where the light readings come from");

/* ---- start and end ------------------------------------------------------------------------------- */

void
hakios_backlight_init(void)
{
	thread_t thread;
	uint32_t value;

	bl_choose();
	if (PE_parse_boot_argn("bl_level", &value, sizeof(value))) {
		user_level = value > BL_LEVEL_MAX ? BL_LEVEL_MAX : value;
	}
	if (PE_parse_boot_argn("bl_auto", &value, sizeof(value))) {
		automatic = value != 0;
	}
	if (PE_parse_boot_argn("bl_floor", &value, sizeof(value))) {
		soft_floor = value > 256 ? 256 : value;
	}
	say("backlight: board %s, backend %s%s, level %u%s\n", profile.board, bl_backend_names[profile.backend],
	    mode == 1 ? " (backlight=1: looking only)" : "", user_level, automatic ? ", automatic" : "");
	if (profile.backend == BL_DCS) {
		if (!dcs_start() || mode < 2) {
			profile.backend = BL_NONE;
			return;
		}
		say("backlight: dcs: the panel's brightness is ours: %u to %u, %u byte%s%s, %s mode\n", profile.raw_min,
		    profile.raw_max, profile.bytes, profile.bytes == 1 ? "" : "s", profile.bytes == 2 ?
		    (profile.little_endian ? " LSB first" : " MSB first") : "", profile.video_mode ? "video" : "command");
	}
	if (profile.backend == BL_NONE) {
		return;
	}
	if (kernel_thread_start(bl_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "backlight");
		thread_deallocate(thread);
	}
}

/*
 * At the run's end (and on a panic's way out): the panel left lit for the loader and whatever comes next (also when it was dark).
 * Tried also when the backend stopped for the run: a dark panel is worse than one more command the controller may not
 * send, and a send has its own limits of time.
 */
void
hakios_backlight_quiesce(void)
{
	if (profile.backend != BL_DCS || profile.raw_restore == 0) {
		return;
	}
	if (dcs_send(profile.raw_restore)) {
		say("backlight: at the run's end: the panel back at %u\n", profile.raw_restore);
	}
}
