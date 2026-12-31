// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOService.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include "T733Tlmm.h"
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>

extern "C" {
#include "GeniSpi.h"
#include "Fts8203.h"
extern const uint8_t t733_touch_firmware[];
extern const uint32_t t733_touch_firmware_size;
bool t733_touch_hid_start(void);
void t733_touch_hid_frame(const struct Fts8203Frame *);
}

namespace {

/* TouchBoard retains the MMIO maps and protocol buffers for the single touch worker. */
struct TouchBoard {
    IOMemoryMap *maps[6];
    uintptr_t gcc;
    uintptr_t tlmm;
    uintptr_t se;
    uintptr_t wrapper;
    uintptr_t cmddb;
    uintptr_t rpmh;
    struct geni_spi spi;
    struct Fts8203 chip;
};

static TouchBoard board;
static uint32_t started;
static uint32_t displayAwake = 1;
static uint32_t touchPollEnabled;
static uint32_t touchReady;
static uint32_t powerRequest;
static uint32_t powerCompleted;
static int powerResult;

static uint32_t read32(uintptr_t base, uint32_t offset)
{
    uint32_t value = *reinterpret_cast<volatile uint32_t *>(base + offset);
    __asm__ volatile("dmb oshld" ::: "memory");
    return value;
}

static void write32(uintptr_t base, uint32_t offset, uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static bool map(unsigned slot, uint64_t physical, size_t bytes, uintptr_t &address)
{
    IODeviceMemory *memory = IODeviceMemory::withRange(physical, bytes);
    if (!memory) {
        return false;
    }
    board.maps[slot] = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!board.maps[slot]) {
        return false;
    }
    address = static_cast<uintptr_t>(board.maps[slot]->getVirtualAddress());
    return address != 0;
}

static void delay(void *, unsigned microseconds)
{
    if (microseconds >= 2000) {
        IOSleep(microseconds / 1000);
        microseconds %= 1000;
    }
    if (microseconds) {
        IODelay(microseconds);
    }
}

static bool waitMask(uintptr_t base, uint32_t offset, uint32_t mask, uint32_t expected)
{
    for (unsigned i = 0; i < 1000; ++i) {
        if ((read32(base, offset) & mask) == expected) {
            return true;
        }
        IODelay(10);
    }
    printf("T733 touch: clock timeout reg=%x value=%x mask=%x expected=%x\n",
        offset, read32(base, offset), mask, expected);
    return false;
}

static bool enableClock(uint32_t voteRegister, uint32_t voteMask, uint32_t branchRegister, bool hasHwcg)
{
    uint32_t before = read32(board.gcc, voteRegister);
    write32(board.gcc, voteRegister, before | voteMask);
    uint32_t after = read32(board.gcc, voteRegister);
    uint32_t branch = read32(board.gcc, branchRegister);
    bool hwcg = hasHwcg && (branch & (1u << 1));
    printf("T733 touch: clock vote-reg=%x mask=%x before=%x after=%x branch-reg=%x cbcr=%x hwcg=%u\n",
        voteRegister, voteMask, before, after, branchRegister, branch, hwcg);
    if ((after & voteMask) != voteMask) {
        printf("T733 touch: clock vote rejected reg=%x mask=%x value=%x\n",
            voteRegister, voteMask, after);
        return false;
    }

    // Yupik AHB branches in HWCG mode stop while idle even with an active APSS vote.
    if (hwcg) {
        printf("T733 touch: clock branch-reg=%x accepted hardware gating\n", branchRegister);
        return true;
    }

    // clk_branch2 accepts CLK_OFF clear or the NOC FSM ON state after voting.
    for (unsigned i = 0; i < 200; ++i) {
        branch = read32(board.gcc, branchRegister);
        if (!(branch & (1u << 31)) || (branch & 0xf0000000u) == 0x20000000u) {
            printf("T733 touch: clock branch-reg=%x running cbcr=%x polls=%u\n",
                branchRegister, branch, i);
            return true;
        }
        IODelay(1);
    }
    printf("T733 touch: clock branch timeout reg=%x cbcr=%x vote-reg=%x vote=%x\n",
        branchRegister, branch, voteRegister, read32(board.gcc, voteRegister));
    return false;
}

static void pin(unsigned gpio, unsigned function, unsigned pull, unsigned drive, bool output, bool high)
{
    uint32_t offset = gpio * 0x1000;
    uint32_t config = read32(board.tlmm, offset);
    if (output) {
        uint32_t value = read32(board.tlmm, offset + 4);
        write32(board.tlmm, offset + 4, (value & ~2u) | (high ? 2u : 0u));
    }
    config &= ~0x3ffu;
    config |= pull | (function << 2) | (drive << 6) | (output ? 1u << 9 : 0u);
    write32(board.tlmm, offset, config);
}

static void gpioOutput(unsigned gpio, bool high)
{
    uint32_t offset = gpio * 0x1000 + 4;
    uint32_t value = read32(board.tlmm, offset);
    write32(board.tlmm, offset, (value & ~2u) | (high ? 2u : 0u));
}

static uint32_t seRead(void *context, uint32_t offset)
{
    return read32(reinterpret_cast<uintptr_t>(context), offset);
}

static void seWrite(void *context, uint32_t offset, uint32_t value)
{
    write32(reinterpret_cast<uintptr_t>(context), offset, value);
}

static void reset(void *, int high)
{
    gpioOutput(50, high != 0);
}

static void stage(void *, const char *name, unsigned value, int result)
{
    printf("T733 touch: %s value=%x result=%d\n", name, value, result);
}

static int transfer(void *, const uint8_t *tx, uint8_t *rx, size_t length)
{
    gpioOutput(59, false);
    int result = geni_spi_transfer(&board.spi, tx, rx, length, 0);
    gpioOutput(59, true);
    if (result) {
        printf("T733 touch: SPI result=%d bytes=%lu irq=%x state=%x tx=%x rx=%x tx-rem=%u rx-rem=%u\n",
            result, (unsigned long)length, board.spi.snap_irq, board.spi.snap_status,
            board.spi.snap_txfs, board.spi.snap_rxfs,
            board.spi.snap_tx_remaining, board.spi.snap_rx_remaining);
        printf("T733 touch: SPI recovery state=%x tx=%x rx=%x\n",
            board.spi.recovery_status, board.spi.recovery_txfs, board.spi.recovery_rxfs);
    }
    return result;
}

static int configure(void)
{
    if (!map(0, 0x00100000, 0x60000, board.gcc) ||
        !map(1, 0x0f100000, 0x100000, board.tlmm) ||
        !map(2, 0x00a98000, 0x4000, board.se) ||
        !map(3, 0x00ac0000, 0x2000, board.wrapper)) {
        return -12;
    }

    // Wrapper 1 AHB votes precede SE14 clock and register access.
    if (!enableClock(0x52008, 1u << 20, 0x18004, true) ||
        !enableClock(0x52008, 1u << 21, 0x18008, true)) {
        return -110;
    }

    printf("T733 touch: GCC rcg=%x cfg=%x branch=%x vote=%x\n",
        read32(board.gcc, 0x18730), read32(board.gcc, 0x18734),
        read32(board.gcc, 0x1872c), read32(board.gcc, 0x52000));
    // SRC_SEL=0 selects the 19.2 MHz XO; HID_DIV=1 divides by one, M/N mode is off.
    uint32_t config = read32(board.gcc, 0x18734);
    write32(board.gcc, 0x18734, (config & ~0x371fu) | 1u);
    write32(board.gcc, 0x18730, read32(board.gcc, 0x18730) | 1u);
    if (!waitMask(board.gcc, 0x18730, 1u, 0)) {
        return -110;
    }
    if (!enableClock(0x52000, 1u << 13, 0x1872c, false)) {
        return -110;
    }

    pin(56, 1, 0, 2, false, false);
    pin(57, 1, 0, 2, false, false);
    pin(58, 1, 0, 2, false, false);
    pin(59, 0, 0, 2, true, true);
    printf("T733 touch: pin50 skipped (gxp)");
    pin(80, 0, 0, 2, false, false);
    pin(81, 0, 3, 3, false, false);
    /* UNIXNU 2026-11-13 gxp2: never touch the gpio50 page, reading it aborts the kernel. */
    printf("T733 touch: panel-select=%u irq=%u cs=%x",
        read32(board.tlmm, 80 * 0x1000 + 4) & 1,
        read32(board.tlmm, 81 * 0x1000 + 4) & 1,
        read32(board.tlmm, 59 * 0x1000 + 4));

    board.spi.se = {reinterpret_cast<void *>(board.se), seRead, seWrite, delay};
    board.spi.wrapper = {reinterpret_cast<void *>(board.wrapper), seRead, seWrite, delay};
    board.spi.poll_only = 1;
    board.spi.poll_limit = 30000;
    board.spi.allow_fifo_disabled = 1;
    int result = geni_spi_read_info(&board.spi);
    printf("T733 touch: GENI result=%d fw=%x proto=%u if-disable=%x fifo=%ux%u rx-depth=%u status=%x wrapper=%x\n",
        result, board.spi.info.fw_revision, board.spi.info.protocol, board.spi.info.if_disable,
        board.spi.info.tx_fifo_depth, board.spi.info.fifo_width_bits,
        board.spi.info.rx_fifo_depth, board.spi.info.geni_status, board.spi.info.qup_hw_version);
    if (result) {
        return result;
    }
    if (board.spi.info.geni_status & GENI_STATUS_M_ACTIVE) {
        return -16;
    }
    result = geni_spi_init(&board.spi);
    if (!result) {
        result = geni_spi_setup(&board.spi, 0, 1);
    }
    if (!result) {
        result = geni_spi_set_clock(&board.spi, 4800000, 19200000, 0);
    }
    board.chip.io = {nullptr, transfer, delay, reset, stage};
    return result;
}

static void reportFrameFailure(int result, unsigned failures)
{
    const uint8_t *head = board.chip.frame_head;
    printf("T733 touch: frame result=%d count=%u wire-status=%x irq=%u head=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
        result, failures, board.chip.last_status,
        read32(board.tlmm, 81 * 0x1000 + 4) & 1,
        head[0], head[1], head[2], head[3], head[4], head[5], head[6], head[7],
        head[8], head[9], head[10], head[11], head[12], head[13], head[14], head[15]);
}

static uint32_t touchPending;

static void touchInterrupt(unsigned, void *)
{
    __atomic_store_n(&touchPending, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(&touchPending));
}

static void armTouchAfterFirmware(void)
{
    // A low line gets one initial read; a completed pulse retains its raw latch.
    t733_tlmm_irq_mask(81);
    if (t733_tlmm_level(81) == 0) {
        t733_tlmm_irq_ack(81);
        touchInterrupt(81, nullptr);
    } else {
        t733_tlmm_irq_rearm(81);
    }
}

static void waitForTouchEvent(void)
{
    while (!__atomic_exchange_n(&touchPending, 0u, __ATOMIC_ACQ_REL)) {
        assert_wait(reinterpret_cast<event_t>(&touchPending), THREAD_UNINT);
        if (__atomic_load_n(&touchPending, __ATOMIC_ACQUIRE)) {
            clear_wait(current_thread(), THREAD_AWAKENED);
        }
        thread_block(THREAD_CONTINUE_NULL);
    }
}

/* UNIXNU 2026-11-13 gxp: bit-bang a Goodix Berlin register read over every
   clk/cs/mosi/miso assignment of gpio 52..55 to find the real touch wiring. */
static bool gxRead(unsigned gpio)
{
    return (read32(board.tlmm, gpio * 0x1000u + 4u) & 1u) != 0;
}

static void gxXfer(unsigned clk, unsigned mosi, unsigned miso, unsigned cs,
                   const uint8_t *tx, uint8_t *rx, size_t length)
{
    gpioOutput(cs, false);
    for (size_t i = 0; i < length; i++) {
        uint8_t out = tx ? tx[i] : 0xff;
        uint8_t in = 0;
        for (int bit = 7; bit >= 0; bit--) {
            gpioOutput(mosi, ((out >> bit) & 1) != 0);
            delay(nullptr, 4);
            gpioOutput(clk, true);
            delay(nullptr, 4);
            if (gxRead(miso)) {
                in |= (uint8_t)(1u << bit);
            }
            gpioOutput(clk, false);
            delay(nullptr, 4);
        }
        if (rx) {
            rx[i] = in;
        }
    }
    gpioOutput(cs, true);
    delay(nullptr, 4);
}

static void gxProbeAll(void)
{
    /* UNIXNU 2026-11-13 pwr: sense whether the module 1.8V rail is alive. */
    pin(81, 0, 1, 2, false, false);
    delay(nullptr, 200);
    printf("T733 pwr: irq81 internal-pulldown=%d", gxRead(81) ? 1 : 0);
    pin(81, 0, 3, 2, false, false);
    delay(nullptr, 200);
    printf("T733 pwr: irq81 internal-pullup=%d", gxRead(81) ? 1 : 0);
    pin(55, 0, 1, 2, false, false);
    delay(nullptr, 200);
    printf("T733 pwr: miso55 internal-pulldown=%d", gxRead(55) ? 1 : 0);
    pin(55, 0, 3, 2, false, false);
    delay(nullptr, 200);
    printf("T733 pwr: miso55 internal-pullup=%d", gxRead(55) ? 1 : 0);
    pin(52, 0, 0, 2, false, false);
    pin(53, 0, 0, 2, false, false);
    pin(54, 0, 0, 2, false, false);
    pin(68, 0, 0, 2, false, false);
    pin(96, 0, 0, 2, false, false);
    delay(nullptr, 200);
    printf("T733 pwr: floating 52=%d 53=%d 54=%d tsid68=%d tsid96=%d",
        gxRead(52) ? 1 : 0, gxRead(53) ? 1 : 0, gxRead(54) ? 1 : 0,
        gxRead(68) ? 1 : 0, gxRead(96) ? 1 : 0);
    static const unsigned p[4] = {52, 53, 54, 55};
    if (!board.tlmm) {
        printf("T733 gxp: tlmm not mapped");
        return;
    }
    uint8_t tx[17];
    uint8_t rx[17];
    pin(107, 0, 0, 2, true, true);
    pin(105, 0, 0, 2, true, true);
    delay(nullptr, 10000);
    printf("T733 gxp: avdd on, reset pulse");
    gpioOutput(105, false);
    delay(nullptr, 5000);
    gpioOutput(105, true);
    delay(nullptr, 20000);
    for (unsigned a = 0; a < 4; a++)
    for (unsigned b = 0; b < 4; b++)
    for (unsigned c = 0; c < 4; c++)
    for (unsigned d = 0; d < 4; d++) {
        if (a == b || a == c || a == d || b == c || b == d || c == d) {
            continue;
        }
        unsigned clk = p[a], cs = p[b], mosi = p[c], miso = p[d];
        pin(clk, 0, 0, 2, true, false);
        pin(mosi, 0, 0, 2, true, false);
        pin(miso, 0, 3, 2, false, false);
        pin(cs, 0, 0, 2, true, true);
        gpioOutput(clk, false);
        gpioOutput(mosi, false);
        gpioOutput(cs, true);
        delay(nullptr, 50);
        for (unsigned i = 0; i < sizeof tx; i++) {
            tx[i] = 0x00;
            rx[i] = 0x00;
        }
        tx[0] = 0xF1; tx[1] = 0x00; tx[2] = 0x01; tx[3] = 0x00; tx[4] = 0x68;
        for (unsigned i = 5; i < 9; i++) {
            tx[i] = 0xff;
        }
        gxXfer(clk, mosi, miso, cs, tx, rx, sizeof tx);
        printf("T733 gxp: perm clk=%u cs=%u mosi=%u miso=%u idle=%d",
            clk, cs, mosi, miso, gxRead(miso) ? 1 : 0);
        printf("T733 gxp: data %02x %02x %02x %02x %02x %02x %02x %02x",
            rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15], rx[16]);
    }
    printf("T733 gxp: done");
}

/* UNIXNU 2026-11-14 rpmhldo: enable PM8350C ldoc2 (touch IOVDD) through RPMh. */
static bool rpmhFind(uintptr_t db, const char *name, uint32_t *address)
{
    char nm[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (unsigned i = 0; i < 8 && name[i]; i++) {
        nm[i] = name[i];
    }
    uint32_t magic = read32(db, 4);
    if (magic != 0x0c0330db) {
        printf("T733 rpmh: cmd_db magic=%x bad", magic);
        return false;
    }
    uint32_t want0 = (uint8_t)nm[0] | ((uint32_t)(uint8_t)nm[1] << 8) |
        ((uint32_t)(uint8_t)nm[2] << 16) | ((uint32_t)(uint8_t)nm[3] << 24);
    uint32_t want1 = (uint8_t)nm[4] | ((uint32_t)(uint8_t)nm[5] << 8) |
        ((uint32_t)(uint8_t)nm[6] << 16) | ((uint32_t)(uint8_t)nm[7] << 24);
    for (unsigned slave = 0; slave < 8; slave++) {
        uint32_t h0 = read32(db, 8 + 16 * slave);
        uint32_t h1 = read32(db, 8 + 16 * slave + 4);
        if (!(h0 & 0xffff)) {
            break;
        }
        uint32_t records = 144 + (h0 >> 16);
        uint32_t count = h1 >> 16;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t r0 = read32(db, records + i * 24);
            uint32_t r1 = read32(db, records + i * 24 + 4);
            if (r0 == want0 && r1 == want1) {
                *address = read32(db, records + i * 24 + 16);
                printf("T733 rpmh: found %s addr=%x slave=%u", name, *address, slave);
                return true;
            }
        }
    }
    printf("T733 rpmh: %s not found", name);
    return false;
}

static bool rpmhBatch(uintptr_t rpmh, const uint32_t *addresses, const uint32_t *values, unsigned count)
{
    unsigned tcs = 0;
    for (unsigned spin = 0; spin < 20000; spin++) {
        for (tcs = 0; tcs < 2; tcs++) {
            if (!read32(rpmh, 0xd00 + tcs * 672 + 0x1c)) {
                break;
            }
        }
        if (tcs < 2) {
            break;
        }
        IODelay(10);
    }
    if (tcs == 2) {
        printf("T733 rpmh: no free tcs");
        return false;
    }
    uint32_t base = 0xd00 + tcs * 672;
    uint32_t control = read32(rpmh, base + 0x14);
    write32(rpmh, base + 0x14, control & ~0x01000000u);
    write32(rpmh, base + 0x14, control & ~0x01010000u);
    write32(rpmh, base + 0x14, 0x00010000u);
    write32(rpmh, 0xd08, 1u << tcs);
    for (unsigned i = 0; i < count; i++) {
        write32(rpmh, base + 0x30 + i * 20, 0x10108);
        write32(rpmh, base + 0x34 + i * 20, addresses[i]);
        write32(rpmh, base + 0x38 + i * 20, values[i]);
    }
    uint32_t mask = (1u << count) - 1;
    write32(rpmh, base + 0x10, mask);
    write32(rpmh, base + 0x1c, mask);
    write32(rpmh, base + 0x14, 0x01010000u);
    for (unsigned i = 0; i < 100000; i++) {
        if (read32(rpmh, 0xd04) & (1u << tcs)) {
            printf("T733 rpmh: batch=%u mask=%x tcs=%u ok", count, mask, tcs);
            IOSleep(2);
            return true;
        }
    }
    printf("T733 rpmh: batch=%u tcs=%u timeout", count, tcs);
    return false;
}
static void rpmhEnableTouchRail(void)
{
    if (!map(4, 0x80860000, 0x20000, board.cmddb) || !map(5, 0x18220000, 0x10000, board.rpmh)) {
        printf("T733 rpmh: map failed");
        return;
    }
    uint32_t address = 0;
    if (!rpmhFind(board.cmddb, "ldoc2", &address)) {
        return;
    }
    uint32_t addrs[3] = {address + 0x0u, address + 0x8u, address + 0x4u};
    uint32_t vals[3] = {1800, 7, 1};
    rpmhBatch(board.rpmh, addrs, vals, 3);
    printf("T733 rpmh: ldoc2 programme done");
}
/* UNIXNU 2026-11-14 gxtouch8: real Berlin touch driver: decode the event frame, feed the existing
   FT8203 HID device, and ack each event so the controller can send the next one. */
struct GxMisc {
    unsigned cmdAddr, cmdMaxLen, cmdReplyAddr, cmdReplyLen;
    unsigned fwStateAddr, fwStateLen, fwBufferAddr, fwBufferMaxLen;
    unsigned frameAddr, frameHeadLen, fwAttrLen, fwLogLen;
    unsigned packMax, packVer, stylusLen, mutualLen, selfLen, noiseLen;
    unsigned dataAddr, headLen, pointLen, resX, resY;
    unsigned mutualRaw, selfRaw;
};

static unsigned gxU16(const unsigned char *p, unsigned o)
{
    return (unsigned)p[o] | ((unsigned)p[o + 1] << 8);
}

static unsigned gxU32(const unsigned char *p, unsigned o)
{
    return (unsigned)p[o] | ((unsigned)p[o + 1] << 8) | ((unsigned)p[o + 2] << 16) | ((unsigned)p[o + 3] << 24);
}

static void gxCmd(unsigned char *tx, unsigned char flag, unsigned addr)
{
    tx[0] = flag;
    tx[1] = (unsigned char)(addr >> 24);
    tx[2] = (unsigned char)(addr >> 16);
    tx[3] = (unsigned char)(addr >> 8);
    tx[4] = (unsigned char)addr;
    tx[5] = 0xff; tx[6] = 0xff; tx[7] = 0xff;
}

static unsigned char gxTx[400];
static unsigned char gxRx[400];

static void gxReadAt(unsigned addr, unsigned char *out, unsigned n)
{
    if (n > 380u) n = 380u;
    for (unsigned i = 0; i < n + 8u; i++) { gxTx[i] = 0; gxRx[i] = 0; }
    gxCmd(gxTx, 0xF1, addr);
    gxXfer(54, 53, 52, 55, gxTx, gxRx, 8u + n);
    for (unsigned i = 0; i < n; i++) out[i] = gxRx[8u + i];
}

static void gxWriteByte(unsigned addr, unsigned char value)
{
    for (unsigned i = 0; i < 6u; i++) gxTx[i] = 0;
    gxCmd(gxTx, 0xF0, addr);
    gxTx[5] = value;
    gxXfer(54, 53, 52, 55, gxTx, nullptr, 6u);
}

static bool gxParseMisc(const unsigned char *d, unsigned base, struct GxMisc *m)
{
    unsigned o = base;
    m->cmdAddr = gxU32(d, o); o += 4;
    m->cmdMaxLen = gxU16(d, o); o += 2;
    m->cmdReplyAddr = gxU32(d, o); o += 4;
    m->cmdReplyLen = gxU16(d, o); o += 2;
    m->fwStateAddr = gxU32(d, o); o += 4;
    m->fwStateLen = gxU16(d, o); o += 2;
    m->fwBufferAddr = gxU32(d, o); o += 4;
    m->fwBufferMaxLen = gxU16(d, o); o += 2;
    m->frameAddr = gxU32(d, o); o += 4;
    m->frameHeadLen = gxU16(d, o); o += 2;
    m->fwAttrLen = gxU16(d, o); o += 2;
    m->fwLogLen = gxU16(d, o); o += 2;
    m->packMax = (unsigned)d[o]; o += 1;
    m->packVer = (unsigned)d[o]; o += 1;
    m->stylusLen = gxU16(d, o); o += 2;
    m->mutualLen = gxU16(d, o); o += 2;
    m->selfLen = gxU16(d, o); o += 2;
    m->noiseLen = gxU16(d, o); o += 2;
    m->dataAddr = gxU32(d, o); o += 4;
    m->headLen = gxU16(d, o); o += 2;
    m->pointLen = gxU16(d, o); o += 2;
    m->resX = gxU16(d, o); o += 2;
    m->resY = gxU16(d, o); o += 2;
    m->mutualRaw = gxU32(d, o); o += 4;
    o += 8;
    m->selfRaw = gxU32(d, o);
    if (m->dataAddr < 0x1000u || m->dataAddr > 0x100000u) return false;
    if (m->headLen != 8u) return false;
    if (m->pointLen < 6u || m->pointLen > 32u) return false;
    return true;
}

/* The panel reports 1080x2400 in tenths of a pixel; the HID layer below
   normalises FT8203 1600x2560 raw coordinates, so rescale into that space. */
static void gxTouch8(void)
{
    pin(107, 0, 0, 2, true, true);
    pin(105, 0, 0, 2, true, true);
    pin(54, 0, 0, 2, true, false);
    pin(53, 0, 0, 2, true, false);
    pin(52, 0, 3, 2, false, false);
    pin(55, 0, 0, 2, true, true);
    gpioOutput(54, false);
    gpioOutput(55, true);
    IOSleep(20);
    gpioOutput(105, false);
    IOSleep(10);
    gpioOutput(105, true);
    IOSleep(200);

    static unsigned char info[256];
    gxReadAt(0x10070, info, 256);
    struct GxMisc m;
    bool ok = false;
    for (unsigned b = 47u; b < 50u; b++) { if (gxParseMisc(info, b, &m)) { ok = true; break; } }
    printf("T733 gx8: ic ok=%d data=%x head=%u point=%u res=%ux%u", ok ? 1 : 0, m.dataAddr, m.headLen, m.pointLen, m.resX, m.resY);
    if (!ok) return;

    static struct Fts8203Frame frame;
    unsigned events = 0;
    unsigned reports = 0;
    unsigned idleLoops = 0;
    uint16_t previous = 0;
    for (unsigned loop = 0; ; loop++) {
        unsigned char head[8];
        gxReadAt(m.dataAddr, head, 8u);
        if (head[0] & 0x40u) {
            printf("T733 gx8: request st=%02x type=%02x", head[0], head[2]);
            gxWriteByte(m.dataAddr, 0);
            delay(nullptr, 2000);
            continue;
        }
        if (head[0] & 0x40u) {
            printf("T733 gx8: request st=%02x type=%02x", head[0], head[2]);
            gxWriteByte(m.dataAddr, 0);
            delay(nullptr, 2000);
            continue;
        }
        if (head[0] & 0x40u) {
            printf("T733 gx8: request st=%02x type=%02x", head[0], head[2]);
            gxWriteByte(m.dataAddr, 0);
            delay(nullptr, 2000);
            continue;
        }
        if (head[0] & 0x40u) {
            printf("T733 gx8: request st=%02x type=%02x", head[0], head[2]);
            gxWriteByte(m.dataAddr, 0);
            delay(nullptr, 2000);
            continue;
        }
        if (head[0] != 0u) {
            unsigned count = head[2] & 0x0fu;
            if (count > 10u) count = 10u;
            unsigned char body[84];
            gxReadAt(m.dataAddr + 8u, body, count * 8u + 2u);
            unsigned calc = ((unsigned)head[0] + head[1] + head[2]) & 0xffu;
            uint16_t active = 0;
            for (unsigned i = 0; i < count; i++) {
                const unsigned char *p = body + i * 8u;
                unsigned id = (p[0] >> 4) & 0x0fu;
                if (id >= 10u) continue;
                unsigned xraw = gxU16(p, 2);
                unsigned yraw = gxU16(p, 4);
                frame.x[id] = (uint16_t)((uint64_t)xraw * 1599u / 10800u);
                frame.y[id] = (uint16_t)((uint64_t)yraw * 2559u / 24000u);
                active = (uint16_t)(active | (1u << id));
                if (events < 20u || (events % 500u) == 0u) {
                    printf("T733 gx8: pt id=%u st=%02x x=%u y=%u w=%u", id, p[0], frame.x[id], frame.y[id], gxU16(p, 6));
                }
            }
            frame.active = active;
            frame.down = (uint16_t)(active & ~previous);
            frame.up = (uint16_t)(previous & ~active);
            previous = active;
            ++events;
            t733_touch_hid_frame(&frame);
            ++reports;
            if (events <= 20u || (events % 500u) == 0u) {
                printf("T733 gx8: ev=%u st=%02x n=%u sum=%02x calc=%02x act=%x down=%x up=%x reports=%u",
                    events, head[0], count, gxU16(head, 6), calc, active, frame.down, frame.up, reports);
            }
            gxWriteByte(m.dataAddr, 0);
        } else {
            ++idleLoops;
        }
        if ((loop % 5000u) == 0u) {
            printf("T733 gx8: alive t=%us ev=%u reports=%u idle=%u", loop / 500u, events, reports, idleLoops);
        }
        delay(nullptr, 2000);
    }
    printf("T733 gx8: done ev=%u reports=%u idle=%u", events, reports, idleLoops);
}
static void worker(void *, wait_result_t)
{
    OSDictionary *matching = IOService::resourceMatching("IOBSD");
    IOService *bsd = matching ? IOService::waitForMatchingService(matching, 60000000000ULL) : nullptr;
    OSSafeReleaseNULL(matching);
    if (!bsd) {
        printf("T733 touch: IOBSD unavailable\n");
        thread_terminate(current_thread());
        return;
    }
    bsd->release();

    rpmhEnableTouchRail();
    int result = configure();
    if (!touchPollEnabled) {
        // Keep the wiring scans available in diagnostic mode (t733-touch=1).
        IOSleep(150);
        printf("T733 touch: probe with avdd high");
        gxProbeAll();
        gpioOutput(107, false);
        IOSleep(50);
        printf("T733 touch: probe with avdd low");
        gxProbeAll();
    } else {
        printf("T733 touch: known Goodix wiring, skipping diagnostic scans result=%d\n", result);
    }
    /* gx8 performs the known-good reset before reading IC info. */
    if (!t733_touch_hid_start()) {
        printf("T733 touch: HID device unavailable");
        thread_terminate(current_thread());
        return;
    }
    printf("T733 touch: HID up, starting gx8 poll");
    /* UNIXNU 2026-11-16 touchpoll: t733-touch=2 enables the Goodix Berlin loop. */
    if (touchPollEnabled) {
        printf("T733 touch: poll enabled\n");
        gxTouch8();
        printf("T733 touch: gx8 returned");
    } else {
        printf("T733 touch: poll skipped (t733-touch=1)");
    }
    printf("T733 touch: gx8 finished, worker idle");
    thread_terminate(current_thread());
    return;

    unsigned failures = 0;
    unsigned recoveries = 0;
    unsigned frames = 0;
    uint16_t lastActive = 0;
    struct Fts8203Frame frame = {};
    bool awake = true;
    for (;;) {
        waitForTouchEvent();
        const uint32_t request = __atomic_load_n(&powerRequest, __ATOMIC_ACQUIRE);
        const bool wanted = __atomic_load_n(&displayAwake, __ATOMIC_ACQUIRE) != 0;
        if (wanted != awake) {
            t733_tlmm_irq_mask(81);
            frame = {};
            frame.up = lastActive;
            t733_touch_hid_frame(&frame);
            lastActive = 0;
            if (wanted) {
                result = fts8203_start(&board.chip, t733_touch_firmware, t733_touch_firmware_size);
            } else {
                result = fts8203_sleep(&board.chip);
            }
            awake = wanted && !result;
            failures = 0;
            recoveries = 0;
            __atomic_store_n(&powerResult, result, __ATOMIC_RELEASE);
            printf("T733 touch: display awake=%u result=%d\n", awake, result);
            if (awake) {
                armTouchAfterFirmware();
            }
        }
        __atomic_store_n(&powerCompleted, request, __ATOMIC_RELEASE);
        if (!awake) {
            continue;
        }
        // The dispatcher acknowledged this frame; raw capture remains enabled during SPI.
        result = fts8203_frame(&board.chip, &frame);
        if (!result) {
            failures = 0;
            t733_touch_hid_frame(&frame);
            if (frame.active != lastActive || frame.down || frame.up || (frame.active && !(frames % 128))) {
                printf("T733 touch: frame=%u contacts=%x down=%x up=%x x0=%u y0=%u delivered=%u irq=%u head=%02x%02x%02x%02x%02x%02x%02x%02x\n", frames,
                    frame.active, frame.down, frame.up, frame.x[0], frame.y[0], t733_tlmm_irq_count(81),
                    read32(board.tlmm, 81 * 0x1000 + 4) & 1,
                    board.chip.frame_head[1], board.chip.frame_head[2], board.chip.frame_head[3],
                    board.chip.frame_head[4], board.chip.frame_head[5], board.chip.frame_head[6],
                    board.chip.frame_head[7], board.chip.frame_head[8]);
            }
            lastActive = frame.active;
            ++frames;
        } else {
            ++failures;
            if (failures == 1) {
                frame = {};
                t733_touch_hid_frame(&frame);
                lastActive = 0;
            }
            if (failures == 1 || !(failures % 640)) {
                reportFrameFailure(result, failures);
                int state = fts8203_state(&board.chip, result != FTS8203_FRAME_EMPTY);
                printf("T733 touch: frame state=%d action=%s\n", state,
                    state == 1 ? "reload-confirmed-rom" : "wait-for-frame");
                if (state == 1) {
                    if (++recoveries > 3) {
                        printf("T733 touch: confirmed ROM recovery limit reached\n");
                        t733_tlmm_irq_mask(81);
                        awake = false;
                        continue;
                    }
                    result = fts8203_start(&board.chip, t733_touch_firmware, t733_touch_firmware_size);
                    printf("T733 touch: recovery=%u result=%d\n", recoveries, result);
                    if (result) {
                        t733_tlmm_irq_mask(81);
                        awake = false;
                        continue;
                    }
                    failures = 0;
                    armTouchAfterFirmware();
                    continue;
                }
            }
        }
        t733_tlmm_irq_rearm(81);
    }
}

} // namespace

extern "C" int t733_touch_display_power(bool awake)
{
    __atomic_store_n(&displayAwake, awake ? 1u : 0u, __ATOMIC_RELEASE);
    const uint32_t request = __atomic_add_fetch(&powerRequest, 1u, __ATOMIC_ACQ_REL);
    if (!__atomic_load_n(&touchReady, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    touchInterrupt(81, nullptr);
    for (unsigned i = 0; i < 600; ++i) {
        if (__atomic_load_n(&powerCompleted, __ATOMIC_ACQUIRE) == request) {
            return __atomic_load_n(&powerResult, __ATOMIC_ACQUIRE);
        }
        IOSleep(5);
    }
    return -60;
}

extern "C" void t733_touch_start(void)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("t733-touch", &enabled, sizeof(enabled)) || enabled == 0) {
        return;
    }
    touchPollEnabled = (enabled >= 2u);
    printf("T733 touch: argument=%u poll=%u", enabled, touchPollEnabled);
    if (__atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL)) {
        return;
    }
    thread_t thread = THREAD_NULL;
    kern_return_t result = kernel_thread_start(worker, nullptr, &thread);
    if (result == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("T733 touch: worker start failed=%d\n", result);
    }
}
