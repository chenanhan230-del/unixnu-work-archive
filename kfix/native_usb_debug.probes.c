/* Source: https://github.com/xyyyds0106/ios-vermeer-lab
 * Revision: d68e05df683f863f054b0f9c063c54d2b1342b2a
 * Upstream file: xnu/vermeer/vermeer_usb_debug.c
 * All Rights Reserved by the original authors for upstream-derived code.
 * No explicit upstream license grant was found. See NOTICE for provenance.
 */
/* NativeUsbDebug owns one DWC3 device controller and permanent DMA buffers.
 * The board supplies SM7325 register windows and stream identifiers in /chosen.
 * Firmware supplies PHY power and clocks; this driver stops its old DMA before
 * assigning the USB stream a private disabled-translation context, initializes
 * CDC ACM and ECM, and polls events. Console writers only append to the RAM ring.
 */
#if XNU_NATIVE_USB_DEBUG
#include "native_usb_log.h"
#include "native_usb_network.h"
#include "vermeer_usb_protocol.h"
#include <arm/caches_internal.h>
#include <kern/clock.h>
#include <IOKit/IOLib.h>
#include <kern/processor.h>
#include <kern/sched_prim.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <mach/thread_act.h>
#include <machine/atomic.h>
#include <machine/machine_routines.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <vm/pmap.h>
#include <vm/vm_kern.h>

extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern ppnum_t pmap_find_phys(pmap_t, addr64_t);
extern void armcpu_dump_smp(void) __attribute__((weak_import));
extern void native_ufs_dump_stats(void) __attribute__((weak_import));
extern void native_ufs_debug_dump_media(void) __attribute__((weak_import));

/* GIC SPI probe: verifies which INTID the DWC3 controller actually raises. Counting only, because
 * the handler runs in interrupt context - no printing, no allocation, no locks. */
extern volatile uint32_t armcpu_gic_ready;
extern uint32_t armcpu_gic_late_bringup(uint32_t timer);
/* Block-I/O counters owned by NativeUfs; printed with the heartbeat so a stalled launchd says
 * whether the disk is still moving or whether it is waiting on something else entirely. */
extern volatile uint64_t native_ufs_block_reads;
extern volatile uint64_t native_ufs_block_writes;
/* NativeUfs queue/buffer snapshot; tells a wedged command apart from a wedged caller. */
extern void native_ufs_report_queue (void);
/* Last unix syscall entered: a runnable userland thread that never returns shows up here. */
extern volatile uint32_t native_last_syscall_code;
extern volatile uint32_t native_last_syscall_pid;
extern volatile uint64_t native_syscall_total;
/* workqueue park: does thread_block() return where it must never return? */
extern volatile uint64_t native_wq_park_calls;
extern volatile uint64_t native_wq_park_returns;
extern volatile uint32_t native_wq_park_wait_result;
/* The thread that called mount("/private/var"); marked in the thread dump. */
extern volatile uint32_t native_owner_mount_thread_tid;
/* Per-core timer-IRQ PC samples: where each core was, and whether the same PC keeps coming back. */
extern volatile uint64_t armcpu_sample_pc[8], armcpu_sample_same[8];
extern volatile uint32_t armcpu_sample_el[8], armcpu_sample_tid[8];
/* Ordered syscall tail and per-pid last call. */
extern volatile uint32_t native_syscall_ring_code[24];
extern volatile uint32_t native_syscall_ring_pid[24];
extern volatile uint64_t native_syscall_ring_seq;
extern volatile uint32_t native_pid_table_pid[8];
extern volatile uint32_t native_pid_table_code[8];
extern volatile uint64_t native_pid_table_count[8];
/* Mount watchdog inputs: did mount() get entered, did it return. */
extern volatile uint32_t native_owner_mount_started;
extern volatile uint32_t native_owner_mount_finished;
/* Exit breadcrumbs: (pid, step) of the last exit path that started. */
extern volatile uint32_t native_exit_pid;
extern volatile uint32_t native_exit_stage;
/* Last failing path lookups (kernel-side copy of the component name). */
extern volatile uint64_t native_namei_seq;
extern volatile int32_t native_namei_error[12];
extern volatile int32_t native_namei_pid[12];
extern volatile char native_namei_path[12][96];
/* USB network counters: a flapping link would explain a network-state poll loop. */
extern void native_usb_net_dump_stats (void) __attribute__((weak_import));
/* Failing syscalls (pid, errno, and for spawn/exec the path). */
extern volatile uint32_t native_fail_code[24];
extern volatile uint32_t native_fail_pid[24];
extern volatile uint32_t native_fail_err[24];
extern volatile uint64_t native_fail_seq;
extern volatile char native_fail_path[24][32];
/* Per-thread last call: joins the thread dump's tid to the syscall it is blocked in. */
extern volatile uint64_t native_tid_table_tid[32];
extern volatile uint32_t native_tid_table_code[32];
extern volatile uint64_t native_tid_table_count[32];
extern volatile uint64_t native_tid_table_arg0[32];
extern volatile uint64_t native_tid_table_arg1[32];
/* workq_kernreturn outcome: does the libdispatch worker loop return instead of parking? */
extern volatile uint32_t native_last_workq_options;
extern volatile int32_t native_last_workq_error;
extern volatile uint64_t native_workq_total;
/* Thread dump lives in osfmk/kern/thread.c: struct thread needs MACH_KERNEL_PRIVATE. */
extern void native_owner_thread_dump (void);
extern void native_owner_mount_stack_dump (void);
/* UNIXNU 2026-11-12: defined in bsd/kern/kern_proc.c (struct thread internals live there). */
extern void native_probe_all_threads (void);
extern void native_probe_cpus (void);
extern volatile uint64_t armcpu_ipi_unmatched;
extern volatile uint64_t armcpu_ipi_pended;
extern volatile uint32_t armcpu_core_timer[8];
extern volatile uint32_t armcpu_core_sgi[8];
extern volatile uint64_t armcpu_ipi_pended_cpu[8];
extern volatile uint64_t armcpu_ipi_unmatched_mpidr;
extern volatile uint64_t armcpu_ipi_first_affinity[8];
extern uint32_t armcpu_gic_step(uint32_t step);
extern uint32_t armcpu_irq_state(uint32_t *daif, uint32_t *igrpen1, uint32_t *pmr);
extern volatile uint64_t armcpu_timer_interrupts;
extern volatile uint64_t armcpu_ipi_interrupts;
extern uint32_t armcpu_sgi_self(uint32_t intid);
extern volatile uint32_t armcpu_spi_unhandled;
extern volatile uint32_t armcpu_spi_unhandled_id;
extern uint64_t native_ufs_bench(uint32_t iterations, uint64_t *out);
extern void native_ufs_media_report(void) __attribute__((weak_import));
extern uint64_t *native_ufs_link_state(void) __attribute__((weak_import));
extern unsigned int t733_fb_mapping_mode(void);
extern uint64_t t733_console_wait_count(void);
extern unsigned long long t733_vc_baseaddr(void);
extern uint32_t t733_vc_drop_count(void);
extern uint32_t native_ufs_probe_stage(void) __attribute__((weak_import));
extern IOReturn armcpu_spi_register(uint32_t intid, bool edge, void (*handler)(void *),
                                    void *context) __attribute__((weak_import));
extern IOReturn armcpu_spi_enable(uint32_t intid) __attribute__((weak_import));
static uint32_t rd(unsigned off);
static void wr(unsigned off, uint32_t v);
static volatile uint64_t spi_probe_ticks;
static int spi_probe_irq = 255;
static int spi_probe_status = -1;
static void spi_probe_attach(void);

static void spi_probe_handler(void *context)
{
    (void)context;
    spi_probe_ticks++;
    if (spi_probe_ticks == 1) {
        /* GINTSTS (0xc140) is write-1-to-clear and the SPI is level-triggered: acknowledge the
         * source and mask everything, so the line drops and one tick is enough proof. */
        wr(0xc140, rd(0xc140));
        wr(0xc144, 0);
    }
}

extern void t733_cpu_power_dump_stats(void) __attribute__((weak_import));
extern void native_ram_block_dump_stats(void) __attribute__((weak_import));
extern void t733_tlmm_dump_stats(void) __attribute__((weak_import));
extern void t733_pmic_keys_dump(void) __attribute__((weak_import));
extern void t733_display_dump(void) __attribute__((weak_import));
extern void native_adreno_metal_dump_stats(void) __attribute__((weak_import));
extern uint32_t native_adreno_gpu_profile_start(uint32_t) __attribute__((weak_import));
extern void native_adreno_gpu_profile_stop(void) __attribute__((weak_import));
extern void native_adreno_gpu_profile_dump(void) __attribute__((weak_import));
extern void native_usb_net_receive(const void *, unsigned) __attribute__((weak_import));
extern void native_usb_net_set_link(int) __attribute__((weak_import));
/* PSCI SYSTEM_RESET over SMC32 (0x84000009), the same conduit ArmCpu uses for PSCI CPU_ON.
 * If the firmware refuses, say so and spin: a visible line beats a silent hang. */
static void
native_soc_reset(void)
{
	register uint64_t x0 __asm__("x0") = 0x84000009ull;

	__asm__ volatile ("smc #0" : "+r" (x0)
	    : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
	        "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
	printf("NativeUsbDebug: PSCI SYSTEM_RESET returned %llx; the firmware refused, spinning\n",
	    (unsigned long long)x0);
	for (;;) {
		__asm__ volatile ("wfe");
	}
}

extern void native_usb_net_start(void) __attribute__((weak_import));
extern void native_usb_net_dump_stats(void) __attribute__((weak_import));

#define GCTL 0xc110
#define GEVNTADRLO 0xc400
#define GEVNTADRHI 0xc404
#define GEVNTSIZ 0xc408
#define GEVNTCOUNT 0xc40c
#define GDBGFIFOSPACE 0xc160
#define GTXFIFOSIZ(n) (0xc300 + 4 * (n))
#define GRXFIFOSIZ 0xc380
#define DCFG 0xc700
#define DCTL 0xc704
#define DEVTEN 0xc708
#define DSTS 0xc70c
#define DALEPENA 0xc720
#define EPBASE(n) (0xc800 + 16 * (n))
#define RUN (1u << 31)
#define RESET (1u << 30)
#define HALTED (1u << 22)
#define KEEP_CONNECT (1u << 19)
#define ACTIVE (1u << 10)
#define FORCE_REMOVE (1u << 11)
#define SET_CONFIG 1
#define SET_RESOURCE 2
#define STALL 4
#define CLEAR_STALL 5
#define START 6
#define END 8
#define START_CONFIG 9
#define T_NORMAL (1u << 4)
#define T_SETUP (2u << 4)
#define T_STATUS2 (3u << 4)
#define T_STATUS3 (4u << 4)
#define T_DATA (5u << 4)
#define HWO 1u
#define TRB_LAST (1u << 1)
#define TRB_CONTINUE_SHORT (1u << 3)
#define TRB_CHAIN (1u << 2)
#define TRB_COMPLETION_EVENT (1u << 11)
#define TRB_FLAGS (HWO | 2u | (1u << 10) | (1u << 11))
#define EVENTS 0
#define EVENT_SIZE 4096
/* Separate cache lines: hardware never shares a dirty CPU-owned TRB line. */
#define SETUP 0x1300
#define DATA 0x1400
#define NOTIFY 0x1700
#define RX 0x1800
#define TX 0x2000
#define RX_SIZE 512
#define TX_SIZE 2048
#define DMA_SIZE VUSB_DMA_SIZE
/* Set to 0 to inherit whatever the firmware left in the controller instead of issuing a device
 * core soft reset. A reset discards the FIFO and endpoint configuration that the previous owner
 * (U-Boot's fastboot gadget, running milliseconds earlier) had working, and this driver restores
 * only part of it - the leading suspect for control-IN transfers that retire without moving any
 * data. Set back to 1 to restore the reset behaviour. */
#define CTRL_SOFT_RESET 0
/* Timer-driven poller. It used to "die after the first print", and the print itself is the leading
 * suspect: printf from a thread_call context can block on the console lock and never return, which
 * kills the chain because the re-arm at the end of the callback is never reached. So the callback
 * now only counts, never prints, and native-usb-timer=1 enables it at runtime for A/B tests. */
#define USE_POLL_TIMER 0
static int timer_arg = 0;
static int timer_ms = 1;   /* re-arm interval; >1 probes whether the delay queue works at all */
/* Safety net: the UFS side only parks the ring after its layout work, so a stall before
 * that point loses the whole log. The USB thread runs early and independently. */
extern int native_ufs_console_ring_dump(int) __attribute__((weak_import));
/* Panic restart through the platform expert hook (ShengPlatformPower resets the SoC for this).
 * The value matches kPEPanicRestartCPU in IOKit/IOPlatformExpert.h, spelled out here so this file
 * does not depend on that header. */
#define T733_PE_PANIC_RESTART_CPU 4
extern int PEHaltRestart(unsigned int type);
/* USB transfer ring and event buffers live here. The linker caps section alignment at page
 * size, so the pool is twice the size and the base is rounded up to DMA_SIZE by hand; the
 * kernel mapping is uniform, so a DMA_SIZE-aligned VA is also DMA_SIZE-aligned in PA. */
static uint8_t dma_pool[DMA_SIZE * 2];

/* Early-boot delays: the timebase is not usable yet (a 1 ms IODelay never returns), so wait a
 * bounded number of iterations instead. Roughly 50 iterations per microsecond. */
static void usb_delay(unsigned usec)
{
    uint64_t start = mach_absolute_time();
    unsigned loops = usec * 50u;
    if (loops < 100u) loops = 100u;
    for (unsigned i = 0; i < loops; i++) {
        __asm__ volatile("yield");
    }
    uint64_t end = mach_absolute_time();
    if (usec >= 1000) {
        printf("NativeUsbDebug: spin %uus t=%llu->%llu\n", usec,
               (unsigned long long)start, (unsigned long long)end);
    }
}
#define NET_NOTIFY 0x3800
#define NET_RX_TRBS 0x4000
#define NET_TX_TRBS 0x4400
#define NET_RX 0x8000
#define NET_TX 0x10000
#define NET_BUFFER_SIZE 2048
#define NET_FRAME_SIZE 1514
#define NET_RX_BATCH_SIZE 16
#define NET_TX_BATCH_SIZE 32
#define NET_QUEUE_SIZE 128
#define ENDPOINTS 10
static const unsigned trb_off[ENDPOINTS] = {
    0x1000, 0x1040, 0x1080, 0x10c0, 0x1100, 0x1140, 0x1180, 0x11c0, 0x1200, 0x1240
};
/* Each physical endpoint owns one TRB slot, but the two control directions share the one at
 * trb_off[0]: a control phase always arms that slot and always names it as the ring base. */
static const char *const usb_strings[] = {
    NULL, "UniXNU", "T733 Kernel Log and Ethernet", "T733DBG001", "027330000001"
};
/* The transmit queue owns copies until the USB worker copies one into DMA. */
static struct {
    uint32_t _Atomic lock, link, generation;
    unsigned head, count;
    struct {
        unsigned length, generation;
        uint8_t frame[NET_FRAME_SIZE];
    } entries[NET_QUEUE_SIZE];
} net_queue;
/* UsbBoard contains the versioned little-endian /chosen property. */
static struct {
    uint32_t version, core, core_size, scratch, phy, eud;
    uint32_t gcc, gcc_size, smmu, smmu_size, stream, protected_stream;
    uint32_t protected_bank, reserved[3];
} board;
static uint32_t _Atomic controller_owner;
static bool ready;
static bool panicking;
static bool tasks_requested;
static char tasks_process_name[64];
static bool cpus_requested;
static bool ufs_requested;
static bool media_requested;
static bool gpio_requested;
static bool dvfs_requested;
static bool display_requested;
static bool gpu_requested;
static bool gpu_profile_start_requested;
static bool gpu_profile_stop_requested;
static bool gpu_profile_dump_requested;
static bool network_requested;
static uint64_t panic_deadline;
static struct {
    vm_offset_t regs, dma, smmu;
    uint64_t pa, cursor, tx_bytes, rx_bytes;
    uint32_t pos, events, setups, mps;
    unsigned resource[ENDPOINTS], requested[ENDPOINTS];
    bool busy[ENDPOINTS], failed, configured, dtr, notify, reconnect;
    unsigned net_alt, net_filter, net_notice;
    bool net_reconfigure, net_discard;
    unsigned net_rx_completed, net_tx_count, net_tx_trbs;
    uint64_t net_tx_frames, net_rx_frames, net_dropped;
    enum { SETUP_PHASE, DATA_PHASE, WAIT2, WAIT3, STATUS_PHASE } phase;
    unsigned pending_len;
    bool data_in, set_line;
    uint8_t coding[7];
    char command[64];
    volatile uint64_t timer_ticks;
    unsigned command_n;
    bool command_overflow;
    int sleep_channel;
    uint64_t tx_start, reset_count, recovery_attempts, recovery_deadline, failures;
    uint32_t last_event, failure_event;
    const char *last_failure;
} u;
static void network_link(bool up);

static uint32_t read_reg(vm_offset_t base, unsigned off)
{
    uint32_t v = *(volatile uint32_t *)(base + off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}
static uint32_t rd(unsigned off)
{
    return read_reg(u.regs, off);
}
static void wr(unsigned off, uint32_t v)
{
    *(volatile uint32_t *)(u.regs + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static void sync_dma(unsigned off, unsigned size)
{
    flush_dcache64((addr64_t)(u.pa + off), size, TRUE);
    __asm__ volatile("dsb sy" ::: "memory");
}
static void fail(const char *why)
{
    if (!u.failed) {
        ++u.failures;
        u.last_failure = why;
        u.failure_event = u.last_event;
        if (!panicking) {
            printf("NativeUsbDebug: recovery needed: %s; DMA retained\n", why);
        }
    }
    u.failed = true;
    network_link(false);
}
static int epcmd(unsigned ep, unsigned cmd, uint32_t p0, uint32_t p1, uint32_t p2)
{
    if ((u.failed && (cmd & 15) != END) || ep >= ENDPOINTS)
        return -1;
    wr(EPBASE(ep) + 8, p0);
    wr(EPBASE(ep) + 4, p1);
    wr(EPBASE(ep), p2);
    wr(EPBASE(ep) + 12, cmd | ACTIVE);
    for (unsigned n = 0; n < 1000; n++) {
        if (panicking && mach_absolute_time() >= panic_deadline)
            return -1;
        uint32_t v = rd(EPBASE(ep) + 12);
        if (!(v & ACTIVE)) {
            if ((v >> 12) & 15) {
                fail("endpoint command status");
                return -1;
            }
            if ((cmd & 15) == START)
                u.resource[ep] = (v >> 16) & 0x7f;
            return 0;
        }
        usb_delay(1);
    }
    fail("endpoint command timeout");
    return -1;
}
static void transfer(unsigned ep, unsigned buf, unsigned length, unsigned kind)
{
    if (u.failed)
        return;
    if (ep >= ENDPOINTS || u.busy[ep] || buf > DMA_SIZE || length > DMA_SIZE - buf) {
        fail("transfer ownership/bounds");
        return;
    }
    unsigned off = trb_off[ep];
    uint64_t p = u.pa + buf, t = u.pa + off;
    volatile uint32_t *trb = (volatile uint32_t *)(u.dma + off);
    trb[0] = (uint32_t)p;
    trb[1] = (uint32_t)(p >> 32);
    trb[2] = length;
    trb[3] = kind | TRB_FLAGS;
    u.requested[ep] = length;
    if (length)
        sync_dma(buf, length);
    sync_dma(off, 16);
    u.busy[ep] = true;
    (void)epcmd(ep, START, (uint32_t)(t >> 32), (uint32_t)t, 0);
}
static int complete(unsigned ep)
{
    if (ep >= ENDPOINTS || !u.busy[ep]) {
        fail("unexpected completion");
        return -1;
    }
    /* Control phases all live in the single shared EP0 ring, so a completion reported on endpoint
     * 0 or 1 reads the same TRB. */
    unsigned at = ep <= 1 ? trb_off[0] : trb_off[ep];
    sync_dma(at, 16);
    volatile uint32_t *t = (volatile uint32_t *)(u.dma + at);
    unsigned left = t[2] & 0xffffff;
    if ((t[3] & HWO) || (t[2] >> 28) || left > u.requested[ep]) {
        fail("invalid DMA completion");
        return -1;
    }
    u.busy[ep] = false;
    return (int)(u.requested[ep] - left);
}
static unsigned tx_fifo_space(unsigned fifo);
/* The control endpoints share one TRB ring, and every STARTTRANSFER names that ring base, exactly
 * as dwc3_ep0_start_trans() does in Linux and U-Boot: the TRB is written at the base and the base
 * address is what the command carries. The direction picks the physical endpoint instead: 0 for
 * OUT phases (SETUP, data OUT, status OUT) and 1 for IN phases (data IN, status IN). */
static void control_phase(unsigned ep, unsigned buf, unsigned length, unsigned kind)
{
    if (u.failed)
        return;
    unsigned off = trb_off[0];
    uint64_t p = u.pa + buf, t = u.pa + off;
    volatile uint32_t *trb = (volatile uint32_t *)(u.dma + off);
    trb[0] = (uint32_t)p;
    trb[1] = (uint32_t)(p >> 32);
    trb[2] = length;
    trb[3] = kind | TRB_FLAGS;
    u.requested[ep] = length;
    u.busy[ep] = true;
    if (length)
        sync_dma(buf, length);
    sync_dma(off, 16);
    unsigned txfree = length ? tx_fifo_space(0) : 0;
    int started = epcmd(ep, START, (uint32_t)(t >> 32), (uint32_t)t, 0);
    static unsigned logged;
    if (logged++ < 32 && !panicking)
        printf("NativeUsbDebug: ctrl ep=%u len=%u type=%02x slot=%llx start=%d failed=%d txfree=%u\n",
               ep, length, kind & 0xff, (unsigned long long)t, started, (int)u.failed, txfree);
}
/* Drop the CPU's copy of a TRB and reload it, so the HWO bit shows whether the core fetched it. */
static void reload_trb(unsigned ep)
{
    uintptr_t va = (uintptr_t)u.dma + trb_off[ep];
    __asm__ volatile("dc civac, %0" : : "r"(va) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
/* Free space in TX FIFO 0, the FIFO that endpoint 1 (control IN) is configured with. If the core
 * staged the descriptor this drops by roughly the transfer length; if it stays flat the core never
 * moved the data at all and the fault is below the TRB layer. */
static unsigned tx_fifo_space(unsigned fifo)
{
    wr(GDBGFIFOSPACE, fifo & 0x1f);
    return (rd(GDBGFIFOSPACE) >> 16) & 0xffff;
}
static void setup_arm(void)
{
    u.phase = SETUP_PHASE;
    transfer(0, SETUP, 8, T_SETUP);
}
static void stall(void)
{
    /* A stall aborts whatever EP0 was doing; the shared TRB is re-armed right after. */
    u.busy[0] = u.busy[1] = false;
    (void)epcmd(0, STALL, 0, 0, 0);
    setup_arm();
}
static void receive_arm(void)
{
    transfer(2, RX, RX_SIZE, T_NORMAL);
}
static void network_link(bool up)
{
    os_atomic_store(&net_queue.link, up ? 1 : 0, release);
    if (!up) {
        os_atomic_inc(&net_queue.generation, relaxed);
    }
}

int native_usb_net_transmit(const void *frame, unsigned length)
{
    if (!frame || length < 14 || length > NET_FRAME_SIZE) {
        return EMSGSIZE;
    }
    unsigned generation = os_atomic_load(&net_queue.generation, acquire);
    if (!os_atomic_load(&net_queue.link, acquire)) {
        return ENETDOWN;
    }
    if (!os_atomic_cmpxchg(&net_queue.lock, 0, 1, acquire)) {
        return EAGAIN;
    }
    int error = 0;
    if (!os_atomic_load(&net_queue.link, acquire) ||
        generation != os_atomic_load(&net_queue.generation, acquire)) {
        error = ENETDOWN;
    } else if (net_queue.count == NET_QUEUE_SIZE) {
        error = ENOBUFS;
    } else {
        unsigned slot = (net_queue.head + net_queue.count) % NET_QUEUE_SIZE;
        net_queue.entries[slot].generation = generation;
        net_queue.entries[slot].length = length;
        memcpy(net_queue.entries[slot].frame, frame, length);
        ++net_queue.count;
    }
    os_atomic_store(&net_queue.lock, 0, release);
    return error;
}

static void network_alt(unsigned alt)
{
    network_link(false);
    u.net_reconfigure = true;
    for (unsigned ep = 6; ep <= 7; ++ep) {
        if (u.busy[ep] && u.resource[ep]) {
            if (epcmd(ep, END | FORCE_REMOVE | (u.resource[ep] << 16), 0, 0, 0)) {
                return;
            }
            u.busy[ep] = false;
        }
    }
    wr(DALEPENA, rd(DALEPENA) & ~((1u << 6) | (1u << 7)));
    u.net_alt = alt;
    u.net_filter = alt ? 0x0e : 0;
    u.net_discard = false;
    u.net_rx_completed = u.net_tx_count = u.net_tx_trbs = 0;
    u.net_notice = 1;
}

static void stop_transfers(void)
{
    network_link(false);
    u.net_alt = u.net_notice = 0;
    u.net_reconfigure = u.net_discard = false;
    u.net_rx_completed = u.net_tx_count = u.net_tx_trbs = 0;
    if (u.busy[3]) {
        u.cursor = u.tx_start;
    }
    for (unsigned ep = 0; ep < ENDPOINTS; ep++) {
        if (u.busy[ep]) {
            if (u.resource[ep] && !epcmd(ep, END | FORCE_REMOVE | (u.resource[ep] << 16), 0, 0, 0)) {
                u.busy[ep] = false;
            }
        }
    }
    u.configured = false;
    u.dtr = false;
    u.notify = false;
}
static void configure(void)
{
    if (u.configured || u.failed)
        return;
    if (epcmd(0, START_CONFIG | (2u << 16), 0, 0, 0) ||
        epcmd(2, SET_CONFIG, (2u << 1) | (u.mps << 3), (1u << 8) | (2u << 25), 0) ||
        epcmd(2, SET_RESOURCE, 1, 0, 0) ||
        epcmd(3, SET_CONFIG, (2u << 1) | (u.mps << 3) | (1u << 17), (1u << 8) | (3u << 25), 0) ||
        epcmd(3, SET_RESOURCE, 1, 0, 0) ||
        epcmd(5, SET_CONFIG, (3u << 1) | (16u << 3) | (2u << 17),
              (1u << 8) | (8u << 16) | (5u << 25), 0) ||
        epcmd(5, SET_RESOURCE, 1, 0, 0) ||
        epcmd(6, SET_CONFIG, (2u << 1) | (u.mps << 3),
              (1u << 8) | (1u << 9) | (6u << 25), 0) ||
        epcmd(6, SET_RESOURCE, 1, 0, 0) ||
        epcmd(7, SET_CONFIG, (2u << 1) | (u.mps << 3) | (3u << 17),
              (1u << 8) | (7u << 25), 0) ||
        epcmd(7, SET_RESOURCE, 1, 0, 0) ||
        epcmd(9, SET_CONFIG, (3u << 1) | (16u << 3) | (4u << 17),
              (1u << 8) | (8u << 16) | (9u << 25), 0) ||
        epcmd(9, SET_RESOURCE, 1, 0, 0))
        return;
    wr(DALEPENA, 3 | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 9));
    u.configured = true;
    receive_arm();
    u.net_notice = 1;
    printf("NativeUsbDebug: CDC ACM/ECM configured, bulk MPS %u\n", u.mps);
}
static unsigned string_desc(unsigned index, uint8_t *data)
{
    if (!index) {
        data[0] = 4;
        data[1] = 3;
        data[2] = 9;
        data[3] = 4;
        return 4;
    }
    if (index >= sizeof(usb_strings) / sizeof(usb_strings[0]))
        return 0;
    unsigned n = 2;
    for (const char *s = usb_strings[index]; *s && n < 126; s++) {
        data[n++] = (uint8_t)*s;
        data[n++] = 0;
    }
    data[0] = (uint8_t)n;
    data[1] = 3;
    return n;
}
static void handle_setup(void)
{
    sync_dma(SETUP, 8);
    const uint8_t *s = (const uint8_t *)(u.dma + SETUP);
    uint8_t *data = (uint8_t *)(u.dma + DATA);
    unsigned value = s[2] | (s[3] << 8), index = s[4] | (s[5] << 8), length = s[6] | (s[7] << 8),
             n = 0;
    int kind = vusb_request(s[0], s[1], value, index, length);
    u.data_in = (s[0] & 0x80) != 0;
    u.set_line = false;
    if (u.setups++ < 40 && !panicking)
        printf("NativeUsbDebug: setup %02x %02x %04x %04x len%u\n", s[0], s[1], value, index,
               length);
    switch (kind) {
    case VUSB_DESC:
        switch (value >> 8) {
        case 1:
            if (value & 255)
                break;
            memcpy(data, vusb_device, sizeof(vusb_device));
            n = sizeof(vusb_device);
            break;
        case 2:
        case 7:
            if (value & 255)
                break;
            memcpy(data, vusb_config, sizeof(vusb_config));
            n = sizeof(vusb_config);
            data[1] = (uint8_t)(value >> 8);
            /* Configuration and other-speed configuration have opposite MPS. */
            for (unsigned i = 0; i < n; i += data[i])
                if (data[i + 1] == 5 && (data[i + 3] & 3) == 2) {
                    unsigned m = (value >> 8) == 7 ? (u.mps == 512 ? 64 : 512) : u.mps;
                    data[i + 4] = (uint8_t)m;
                    data[i + 5] = (uint8_t)(m >> 8);
                }
            break;
        case 3:
            n = string_desc(value & 255, data);
            break;
        case 6:
            if (!(value & 255)) {
                memcpy(data, vusb_qualifier, sizeof(vusb_qualifier));
                n = sizeof(vusb_qualifier);
            }
            break;
        default:
            break;
        }
        if (!n) {
            stall();
            return;
        }
        break;
    case VUSB_ADDRESS:
        wr(DCFG, (rd(DCFG) & ~(127u << 3)) | (value << 3));
        break;
    case VUSB_CONFIG:
        if (!value && u.configured) {
            u.reconnect = true;
            return;
        }
        if (value)
            configure();
        break;
    case VUSB_GET_CONFIG:
        data[0] = u.configured ? 1 : 0;
        n = 1;
        break;
    case VUSB_STATUS:
        data[0] = data[1] = 0;
        n = 2;
        break;
    case VUSB_INTERFACE:
        if (!u.configured) {
            stall();
            return;
        }
        if (index == 3) {
            network_alt(value);
        }
        break;
    case VUSB_GET_INTERFACE:
        if (!u.configured) {
            stall();
            return;
        }
        data[0] = index == 3 ? u.net_alt : 0;
        n = 1;
        break;
    case VUSB_PACKET_FILTER:
        if (!u.configured) {
            stall();
            return;
        }
        u.net_filter = value;
        break;
    case VUSB_SET_LINE:
        u.set_line = true;
        break;
    case VUSB_GET_LINE:
        memcpy(data, u.coding, 7);
        n = 7;
        break;
    case VUSB_CONTROL:
        if (u.configured) {
            bool old = u.dtr;
            u.dtr = (value & 1) != 0;
            u.notify = true;
            if (u.dtr && !old && !panicking)
                printf("NativeUsbDebug: connected; help/status/ping/replay/tasks/gic/gic0..3/tick\n");
        }
        break;
    case VUSB_BREAK:
        break;
    case VUSB_CLEAR_HALT:
        if (!u.configured || ((index == 3 || index == 0x83) && !u.net_alt)) {
            stall();
            return;
        }
        if (index == 3 || index == 0x83) {
            unsigned filter = u.net_filter;
            network_alt(u.net_alt);
            u.net_filter = filter;
            (void)epcmd((index & 15) * 2 + ((index >> 7) & 1), CLEAR_STALL, 0, 0, 0);
            break;
        }
        if (u.busy[(index & 15) * 2 + ((index >> 7) & 1)]) {
            u.reconnect = true;
            return;
        }
        (void)epcmd((index & 15) * 2 + ((index >> 7) & 1), CLEAR_STALL, 0, 0, 0);
        break;
    default:
        stall();
        return;
    }
    if (u.failed)
        return;
    if (!length) {
        u.phase = WAIT2;
        return;
    }
    u.phase = DATA_PHASE;
    if (u.data_in) {
        /* The core drops a control-IN data TRB that is armed before it reports the data phase
         * ready, so only remember the response here and arm it in the XferNotReady(DATA) window. */
        u.pending_len = n < length ? n : length;
    } else if (u.set_line) {
        /* The core cannot do a non-maxpacket OUT data phase, so arm a full packet and let the
         * host's short packet end the transfer. */
        control_phase(0, DATA, 64, T_DATA);
    } else {
        stall();
    }
}
static void command_line(void)
{
    u.command[u.command_n] = 0;
    if (u.command_overflow)
        printf("T733 DEBUG: command too long\n");
    else if (!strcmp(u.command, "ping"))
        printf("T733 DEBUG: pong T733DBG001\n");
    else if (u.command[0] == 'g' && u.command[1] == 'i' && u.command[2] == 'c' &&
             u.command[3] >= '0' && u.command[3] <= '3' && u.command[4] == 0) {
        uint32_t step = (uint32_t)(u.command[3] - '0');
        printf("T733 GIC: step %u ...\n", (unsigned)step);
        uint32_t ready = armcpu_gic_step(step);
        printf("T733 GIC: step %u done ready=%u\n", (unsigned)step, (unsigned)ready);
    }
    else if (!strcmp(u.command, "ufsbench")) {
        uint64_t out[5] = {0, 0, 0, 0, 0};
        uint64_t rc = native_ufs_bench ? native_ufs_bench(200, out) : 91;
        printf("T733 UFS: bench rc=%llu commands=%llu submit_avg=%llu poll_avg=%llu polls_avg=%llu total=%llu\n",
               (unsigned long long)rc, (unsigned long long)out[2], (unsigned long long)out[0],
               (unsigned long long)out[1], (unsigned long long)out[4], (unsigned long long)out[3]);
    }
    else if (!strcmp(u.command, "ufsx")) {
        uint64_t *st = native_ufs_link_state ? native_ufs_link_state() : 0;
        if (!st) {
            printf("T733 UFSX: unavailable\n");
        } else {
            printf("T733 UFSX: stage=%llu flags=%llx probe=%u\n",
                   (unsigned long long)st[0], (unsigned long long)st[1],
                   (unsigned)(native_ufs_probe_stage ? native_ufs_probe_stage() : 0));
            printf("T733 UFSX: pwm=%llu/%llu d0=%llu/%llu d1=%llu/%llu\n",
                   (unsigned long long)st[2], (unsigned long long)st[3],
                   (unsigned long long)st[4], (unsigned long long)st[5],
                   (unsigned long long)st[6], (unsigned long long)st[7]);
            printf("T733 UFSX: hs1=%llu/%llu hs4=%llu/%llu\n",
                   (unsigned long long)st[8], (unsigned long long)st[9],
                   (unsigned long long)st[10], (unsigned long long)st[11]);
            printf("T733 UFSX: pwr=%llx/%llx/%llx attrs=%llx %llx steps=%llx/%llx cnt=%llx\n",
                   (unsigned long long)st[12], (unsigned long long)st[13],
                   (unsigned long long)st[14], (unsigned long long)st[15],
                   (unsigned long long)st[16], (unsigned long long)st[17],
                   (unsigned long long)st[18], (unsigned long long)st[19]);
        }
    }
    else if (!strcmp(u.command, "media")) {
        printf("T733 UFS: media report requested\n");
        if (native_ufs_media_report) native_ufs_media_report();
        else printf("T733 UFS: media report unavailable\n");
    }
    else if (!strcmp(u.command, "sgi")) {
        uint32_t sent = armcpu_sgi_self ? armcpu_sgi_self(0) : 91;
        printf("T733 GIC: sgi0 self sent rc=%u ipi=%llu timer_irq=%llu\n", (unsigned)sent,
               (unsigned long long)armcpu_ipi_interrupts,
               (unsigned long long)armcpu_timer_interrupts);
    }
    else if (!strcmp(u.command, "gic") || !strcmp(u.command, "tick")) {
        uint32_t timer = (u.command[0] == 't') ? 1U : 0U;
        printf("T733 GIC: bring-up timer=%u ...\n", (unsigned)timer);
        uint32_t ready = armcpu_gic_late_bringup(timer);
        spi_probe_status = -1;   /* allow a fresh registration attempt */
        printf("T733 GIC: done ready=%u\n", (unsigned)ready);
        spi_probe_attach();
        printf("T733 IRQ: spi_probe intid=%d status=%d ticks=%llu gic_ready=%u\n", spi_probe_irq,
               spi_probe_status, (unsigned long long)spi_probe_ticks, (unsigned)armcpu_gic_ready);
    }
    else if (!strcmp(u.command, "status")) {
        {
            uint32_t daif = 0, igrpen1 = 0, pmr = 0;
            uint32_t state = armcpu_irq_state ? armcpu_irq_state(&daif, &igrpen1, &pmr) : 0;
            printf("T733 IRQ: daif=%02x igrpen1=%x pmr=%x state=%u timer_irq=%llu ipi=%llu "
                   "unhandled=%u last_unhandled=%u\n", (unsigned)daif, (unsigned)igrpen1,
                   (unsigned)pmr, (unsigned)state, (unsigned long long)armcpu_timer_interrupts,
                   (unsigned long long)armcpu_ipi_interrupts,
                   (unsigned)armcpu_spi_unhandled, (unsigned)armcpu_spi_unhandled_id);
        }
        spi_probe_attach();
        printf("T733 IRQ: spi_probe intid=%d status=%d ticks=%llu gic_ready=%u\n",
               spi_probe_irq, spi_probe_status, (unsigned long long)spi_probe_ticks,
               (unsigned)armcpu_gic_ready);
        printf("T733 DEBUG: T733DBG001 timer=%llu events=%u tx=%llu rx=%llu log=%llu dropped=%llu "
               "overwritten=%llu resets=%llu\n", (unsigned long long)u.timer_ticks,
               
               u.events, u.tx_bytes, u.rx_bytes, native_usb_log_total(), native_usb_log_dropped(),
               native_usb_log_overwritten(), u.reset_count);
        printf("T733 USB: recoveries=%llu failures=%llu last_event=%08x failure_event=%08x last_failure=%s DCTL=%08x DSTS=%08x\n",
               u.recovery_attempts, u.failures, u.last_event, u.failure_event,
               u.last_failure ? u.last_failure : "none", rd(DCTL), rd(DSTS));
        ufs_requested = true;
        gpio_requested = true;
        dvfs_requested = true;
        network_requested = true;
    } else if (!strcmp(u.command, "network")) {
        network_requested = true;
    } else if (!strcmp(u.command, "ufs")) {
        ufs_requested = true;
    } else if (!strcmp(u.command, "gpio")) {
        gpio_requested = true;
    } else if (!strcmp(u.command, "dvfs")) {
        dvfs_requested = true;
    } else if (!strcmp(u.command, "display")) {
        display_requested = true;
    } else if (!strcmp(u.command, "gpu")) {
        gpu_requested = true;
    } else if (!strcmp(u.command, "gpu-profile-start")) {
        gpu_profile_start_requested = true;
    } else if (!strcmp(u.command, "gpu-profile-stop")) {
        gpu_profile_stop_requested = true;
        gpu_profile_dump_requested = true;
    } else if (!strcmp(u.command, "gpu-profile")) {
        gpu_profile_dump_requested = true;
    } else if (!strcmp(u.command, "tasks")) {
        tasks_process_name[0] = '\0';
        tasks_requested = true;
    } else if (!strncmp(u.command, "tasks ", 6) && u.command[6]) {
        strlcpy(tasks_process_name, u.command + 6, sizeof(tasks_process_name));
        tasks_requested = true;
    } else if (!strcmp(u.command, "cpus")) {
        cpus_requested = true;
    } else if (!strcmp(u.command, "media")) {
        media_requested = true;
    } else if (!strcmp(u.command, "reboot")) {
        /* Lets the host exercise the platform restart path without touching the phone: the
         * ShengPlatformPower hook turns kPEPanicRestartCPU into a PSCI SYSTEM_RESET. */
        printf("T733 DEBUG: platform restart requested\n");
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            (void)PEHaltRestart(T733_PE_PANIC_RESTART_CPU);
        }
        printf("T733 DEBUG: restart request returned without resetting\n");
    } else if (!strcmp(u.command, "replay")) {
        if (u.busy[3]) {
            u.tx_start = 0;
        }
        u.cursor = 0;
        printf("T733 DEBUG: replay retained RAM log\n");
    } else if (u.command_n) {
        printf("T733 DEBUG: commands help status ping replay tasks [process-name] cpus ufs media gpio dvfs display gpu network\n");
        printf("T733 DEBUG: GPU capture gpu-profile-start gpu-profile-stop gpu-profile\n");
    }
    u.command_n = 0;
    u.command_overflow = false;
}
static void receive_done(unsigned length)
{
    sync_dma(RX, RX_SIZE);
    u.rx_bytes += length;
    const uint8_t *p = (const uint8_t *)(u.dma + RX);
    for (unsigned i = 0; i < length; i++) {
        if (p[i] == '\r' || p[i] == '\n')
            command_line();
        else if (p[i] >= 32 && p[i] <= 126) {
            if (u.command_n < sizeof(u.command) - 1)
                u.command[u.command_n++] = (char)p[i];
            else
                u.command_overflow = true;
        }
    }
    receive_arm();
}
static void transmit(void)
{
    if (!u.configured || !u.dtr || u.failed)
        return;
    if (u.notify && !u.busy[5]) {
        const uint8_t msg[10] = {0xa1, 0x20, 0, 0, 0, 0, 2, 0, 3, 0};
        memcpy((void *)(u.dma + NOTIFY), msg, sizeof(msg));
        u.notify = false;
        transfer(5, NOTIFY, sizeof(msg), T_NORMAL);
    }
    if (u.busy[3])
        return;
    u.tx_start = u.cursor;
    unsigned n = native_usb_log_copy(&u.cursor, (char *)(u.dma + TX), TX_SIZE);
    /* Serial stream must have a short packet, with no padding/invented bytes. */
    if (n && !(n % u.mps)) {
        n--;
        u.cursor--;
    }
    if (n) {
        transfer(3, TX, n, T_NORMAL);
        u.tx_bytes += n;
    }
}
static bool network_accept(const uint8_t *frame)
{
    const uint8_t host[6] = {2, 0x73, 0x30, 0, 0, 1};
    const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
    if (u.net_filter & 1) {
        return true;
    }
    if (!memcmp(frame, broadcast, 6)) {
        return (u.net_filter & 8) != 0;
    }
    if (frame[0] & 1) {
        return (u.net_filter & 2) != 0;
    }
    return (u.net_filter & 4) && !memcmp(frame, host, 6);
}

static void network_receive(unsigned offset, unsigned length)
{
    sync_dma(offset, NET_BUFFER_SIZE);
    /* A short packet, including a ZLP, terminates exactly one ECM frame.
     * Oversized transfers are discarded through their terminating packet. */
    if (length == NET_BUFFER_SIZE) {
        u.net_discard = true;
    } else {
        if (!u.net_discard && length >= 14 && length <= NET_FRAME_SIZE && native_usb_net_receive) {
            native_usb_net_receive((const void *)(u.dma + offset), length);
            ++u.net_rx_frames;
        } else if (length || u.net_discard) {
            ++u.net_dropped;
        }
        u.net_discard = false;
    }
}

static void network_prepare_trb(unsigned offset, unsigned buffer, unsigned length,
                               unsigned flags)
{
    uint64_t address = u.pa + buffer;
    volatile uint32_t *trb = (volatile uint32_t *)(u.dma + offset);
    trb[0] = (uint32_t)address;
    trb[1] = (uint32_t)(address >> 32);
    trb[2] = length;
    trb[3] = T_NORMAL | HWO | flags;
}

static void network_start_batch(unsigned ep, unsigned offset, unsigned count)
{
    sync_dma(offset, count * 16);
    uint64_t address = u.pa + offset;
    u.busy[ep] = true;
    (void)epcmd(ep, START, (uint32_t)(address >> 32), (uint32_t)address, 0);
}

static void network_receive_batch(void)
{
    u.net_rx_completed = 0;
    for (unsigned index = 0; index < NET_RX_BATCH_SIZE; ++index) {
        unsigned flags = TRB_CONTINUE_SHORT | TRB_COMPLETION_EVENT;
        if (index + 1 == NET_RX_BATCH_SIZE) {
            flags |= TRB_LAST;
        }
        network_prepare_trb(NET_RX_TRBS + index * 16,
                            NET_RX + index * NET_BUFFER_SIZE, NET_BUFFER_SIZE, flags);
    }

    sync_dma(NET_RX, NET_RX_BATCH_SIZE * NET_BUFFER_SIZE);
    network_start_batch(6, NET_RX_TRBS, NET_RX_BATCH_SIZE);
}

static void network_transmit_batch(void)
{
    if (!os_atomic_cmpxchg(&net_queue.lock, 0, 1, acquire)) {
        return;
    }

    u.net_tx_count = u.net_tx_trbs = 0;
    while (net_queue.count && u.net_tx_count < NET_TX_BATCH_SIZE) {
        unsigned slot = net_queue.head;
        net_queue.head = (slot + 1) % NET_QUEUE_SIZE;
        --net_queue.count;
        if (net_queue.entries[slot].generation != os_atomic_load(&net_queue.generation, relaxed) ||
            !network_accept(net_queue.entries[slot].frame)) {
            ++u.net_dropped;
            continue;
        }

        unsigned length = net_queue.entries[slot].length;
        unsigned buffer = NET_TX + u.net_tx_count * NET_BUFFER_SIZE;
        bool needs_zlp = length % u.mps == 0;
        memcpy((void *)(u.dma + buffer), net_queue.entries[slot].frame, length);
        network_prepare_trb(NET_TX_TRBS + u.net_tx_trbs * 16, buffer, length,
                            needs_zlp ? TRB_CHAIN : 0);
        ++u.net_tx_trbs;
        if (needs_zlp) {
            network_prepare_trb(NET_TX_TRBS + u.net_tx_trbs * 16, buffer, 0, 0);
            ++u.net_tx_trbs;
        }
        ++u.net_tx_count;
    }
    os_atomic_store(&net_queue.lock, 0, release);

    if (!u.net_tx_count) {
        return;
    }

    /* Each unchained TRB ends one Ethernet frame, including its explicit ZLP.
     * Only the final frame ends the hardware transfer and returns the batch. */
    volatile uint32_t *last = (volatile uint32_t *)(u.dma + NET_TX_TRBS +
                                                   (u.net_tx_trbs - 1) * 16);
    last[3] |= TRB_LAST | TRB_COMPLETION_EVENT;
    sync_dma(NET_TX, u.net_tx_count * NET_BUFFER_SIZE);
    network_start_batch(7, NET_TX_TRBS, u.net_tx_trbs);
}

static void network_complete_batch(unsigned ep, unsigned type, unsigned status)
{
    if (!u.busy[ep] || u.net_reconfigure) {
        return;
    }
    if (status & 1) {
        fail("ECM transfer bus error");
        return;
    }

    if (ep == 6) {
        /* The controller can finish later slots while earlier events wait in
         * the event ring. CPU reads do not rewrite any active TRB cache line. */
        sync_dma(NET_RX_TRBS, NET_RX_BATCH_SIZE * 16);
        while (u.net_rx_completed < NET_RX_BATCH_SIZE) {
            unsigned index = u.net_rx_completed;
            volatile uint32_t *trb = (volatile uint32_t *)(u.dma + NET_RX_TRBS + index * 16);
            if (trb[3] & HWO) {
                break;
            }
            unsigned left = trb[2] & 0xffffff;
            if ((trb[2] >> 28) || left > NET_BUFFER_SIZE) {
                fail("ECM invalid receive completion");
                return;
            }

            if (!panicking) {
                network_receive(NET_RX + index * NET_BUFFER_SIZE, NET_BUFFER_SIZE - left);
            }
            ++u.net_rx_completed;
        }

        if (type != 1) {
            return;
        }
        if (u.net_rx_completed != NET_RX_BATCH_SIZE) {
            fail("ECM incomplete receive batch");
            return;
        }
    } else {
        if (type != 1) {
            return;
        }
        sync_dma(NET_TX_TRBS, u.net_tx_trbs * 16);
        for (unsigned index = 0; index < u.net_tx_trbs; ++index) {
            volatile uint32_t *trb = (volatile uint32_t *)(u.dma + NET_TX_TRBS + index * 16);
            if ((trb[3] & HWO) || (trb[2] >> 28) || (trb[2] & 0xffffff)) {
                fail("ECM incomplete transmit batch");
                return;
            }
        }
        u.net_tx_frames += u.net_tx_count;
    }

    u.busy[ep] = false;
    u.resource[ep] = 0;
}

static void network_poll(void)
{
    if (panicking || u.failed || u.reconnect || !u.configured) {
        return;
    }
    if (u.net_reconfigure) {
        /* END completion events must be drained before these TRBs are reused. */
        if (rd(GEVNTCOUNT) & 0xffff) {
            return;
        }
        u.net_reconfigure = false;
        if (u.net_alt) {
            if (epcmd(6, SET_CONFIG, (2u << 1) | (u.mps << 3),
                      (1u << 8) | (1u << 9) | (6u << 25), 0) ||
                epcmd(7, SET_CONFIG, (2u << 1) | (u.mps << 3) | (3u << 17),
                      (1u << 8) | (7u << 25), 0)) {
                return;
            }
            wr(DALEPENA, rd(DALEPENA) | (1u << 6) | (1u << 7));
            network_link(native_usb_net_receive != NULL);
        }
    }
    if (u.net_notice && !u.busy[9]) {
        uint8_t msg[16] = {0xa1, 0, 0, 0, 2, 0, 0, 0};
        unsigned size = 8;
        if (u.net_notice == 1) {
            msg[2] = os_atomic_load(&net_queue.link, acquire) ? 1 : 0;
            u.net_notice = msg[2] ? 2 : 0;
        } else {
            msg[1] = 0x2a;
            msg[6] = 8;
            unsigned rate = u.mps == 512 ? 480000000 : 12000000;
            for (unsigned i = 0; i < 4; ++i) {
                msg[8 + i] = msg[12 + i] = (uint8_t)(rate >> (8 * i));
            }
            size = 16;
            u.net_notice = 0;
        }
        memcpy((void *)(u.dma + NET_NOTIFY), msg, size);
        transfer(9, NET_NOTIFY, size, T_NORMAL);
    }
    if (!u.net_alt) {
        return;
    }
    if (!u.busy[6]) {
        network_receive_batch();
    }
    if (!u.failed && !u.busy[7]) {
        network_transmit_batch();
    }
}

static void event(uint32_t e)
{
    u.last_event = e;
    {
        static unsigned logged;
        if (logged < 40) {
            printf("NativeUsbDebug: event %08x\n", e);
            ++logged;
        }
    }
    if (e & 1) {
        if ((e & 0xfe) != 0) {
            fail("unexpected device event format");
            return;
        }
        unsigned type = (e >> 8) & 15;
        if (type == 1) {
            if (u.configured || u.phase != SETUP_PHASE) {
                u.reconnect = true;
                return;
            }
            wr(DCFG, rd(DCFG) & ~(127u << 3));
        } else if (type == 2) {
            unsigned speed = rd(DSTS) & 7;
            if (speed != 0 && speed != 1 && speed != 3) {
                fail("unexpected non-USB2 speed");
                return;
            }
            u.mps = speed == 0 ? 512 : 64;
            (void)epcmd(0, SET_CONFIG, (64u << 3) | (2u << 30), (1u << 8) | (1u << 10), 0);
            (void)epcmd(1, SET_CONFIG, (64u << 3) | (2u << 30), (1u << 8) | (1u << 10) | (1u << 25),
                        0);
            if (!panicking)
                printf("NativeUsbDebug: connected speed=%u\n", speed);
        } else if (!type)
            u.reconnect = true;
        else if (type == 9 || type == 11)
            fail("controller/event overflow");
        return;
    }
    unsigned ep = (e >> 1) & 31, type = (e >> 6) & 15, status = (e >> 12) & 15;
    if ((ep == 6 || ep == 7) && (type == 1 || type == 2)) {
        network_complete_batch(ep, type, status);
        return;
    }
    if (ep <= 1 && type == 2) {
        /* XferInProgress means the core is actually moving this transfer's data, so it separates
         * "the data phase started but the host never answered" from "the data phase never began". */
        static unsigned logged;
        if (logged++ < 8 && !panicking)
            printf("NativeUsbDebug: inprogress ep=%u status=%x phase=%d\n", ep, status,
                   (int)u.phase);
        return;
    }
    if (type == 1) {
        if (ep >= ENDPOINTS || !u.busy[ep] ||
            (u.net_reconfigure && (ep == 6 || ep == 7)))
            return;
        int n = complete(ep);
        if (n < 0)
            return;
        if (status & 1) {
            if (ep == 3) {
                u.cursor = u.tx_start;
            }
            fail("USB transfer bus error");
            return;
        }
        if (ep == 2) {
            if (!panicking)
                receive_done((unsigned)n);
            return;
        }
        if (ep > 1)
            return;
        switch (u.phase) {
        case SETUP_PHASE:
            if (ep != 0 || n != 8)
                fail("setup length");
            else
                handle_setup();
            break;
        case DATA_PHASE:
            if (u.set_line) {
                if (ep != 0 || n != 7) {
                    fail("line coding length");
                    break;
                }
                sync_dma(DATA, 64);
                memcpy(u.coding, (void *)(u.dma + DATA), 7);
            }
            u.phase = WAIT3;
            break;
        case STATUS_PHASE:
            setup_arm();
            break;
        default:
            fail("control completion order");
            break;
        }
    } else if (ep <= 1 && type == 3 && status == 1) {
        /* XferNotReady(DATA): status bit 3 clear means the core has no active transfer on this
         * endpoint, which is the window where it will accept the control data TRB. Arm it here,
         * and the readback afterwards shows whether the core fetched it (HWO cleared). */
        static unsigned logged;
        if (u.phase == DATA_PHASE && ep != (u.data_in ? 1 : 0)) {
            fail("control data direction");
        } else if (u.phase == DATA_PHASE && u.data_in && !u.busy[ep]) {
            control_phase(1, DATA, u.pending_len, T_DATA);
            if (logged++ < 8 && !panicking) {
                reload_trb(0);
                volatile uint32_t *trb = (volatile uint32_t *)(u.dma + trb_off[0]);
                printf("NativeUsbDebug: data armed ep=%u len=%u ctrl=%08x size=%08x tx0=%u tx1=%u\n",
                       ep, u.pending_len, trb[3], trb[2], tx_fifo_space(0), tx_fifo_space(1));
            }
        }
    } else if (ep <= 1 && type == 3 && status == 2 && (u.phase == WAIT2 || u.phase == WAIT3)) {
        unsigned direction = u.phase == WAIT2 ? 1 : (u.data_in ? 0 : 1);
        if (ep != direction) {
            fail("control status direction");
            return;
        }
        unsigned kind = u.phase == WAIT3 ? T_STATUS3 : T_STATUS2;
        u.phase = STATUS_PHASE;
        control_phase(ep, DATA, 0, kind);
    }
}
static void write_reg(vm_offset_t base, unsigned off, uint32_t value)
{
    *(volatile uint32_t *)(base + off) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

/* The USB stream receives a private identity context after DWC3 has halted.
 * Exact-match ownership is required. Other stream entries and global SMMU
 * registers are retained, including the board's protected storage context.
 */
static bool configure_stream(void)
{
    unsigned count = read_reg(u.smmu, 0x20) & 255;
    uint32_t id1 = read_reg(u.smmu, 0x24);
    unsigned banks = id1 & 255;
    unsigned pages = 1U << (((id1 >> 28) & 7) + 1);
    unsigned slot = 0xffffffffU, free_slot = 0xffffffffU, matches = 0;
    bool used[128] = {false};
    if (!count || count > 128 || banks < 2 || banks > 128 || (id1 >> 31) ||
        (pages + banks) * 4096 > board.smmu_size || !(read_reg(u.smmu, 0x28) & (1U << 12))) {
        return false;
    }
    for (unsigned i = 0; i < count; ++i) {
        uint32_t smr = read_reg(u.smmu, 0x800 + 4 * i);
        uint32_t route = read_reg(u.smmu, 0xc00 + 4 * i);
        if (!(smr & 0x80000000U)) {
            free_slot = i;
            continue;
        }
        unsigned mask = (smr >> 16) & 0x7fff;
        if (!((smr ^ board.stream) & ~mask & 0xffff)) {
            printf("NativeUsbDebug: SID=%x slot=%u smr=%08x s2cr=%08x\n", board.stream, i, smr,
                   route);
            if (mask || ++matches > 1) {
                return false;
            }
            slot = i;
        }
        if (((route >> 16) & 3) == 0 && (route & 255) < banks) {
            used[route & 255] = true;
        }
    }
    if (slot == 0xffffffffU) {
        slot = free_slot;
    }
    if (slot == 0xffffffffU) {
        return false;
    }
    if (matches && ((read_reg(u.smmu, 0xc00 + 4 * slot) >> 16) & 3) == 1) {
        return true;
    }

    unsigned bank = banks;
    for (unsigned i = 1; i < banks; ++i) {
        if (i != board.protected_bank && !used[i] && !(read_reg(u.smmu, (pages + i) * 4096) & 1)) {
            bank = i;
            break;
        }
    }
    if (bank == banks) {
        return false;
    }
    unsigned cb = (pages + bank) * 4096;
    write_reg(u.smmu, cb, 0);
    write_reg(u.smmu, 0x1800 + 4 * bank, 1);
    write_reg(u.smmu, 0x1000 + 4 * bank, 0x10000);
    if ((read_reg(u.smmu, cb) & 1) || !(read_reg(u.smmu, 0x1800 + 4 * bank) & 1)) {
        return false;
    }
    write_reg(u.smmu, 0xc00 + 4 * slot, bank);
    write_reg(u.smmu, 0x800 + 4 * slot, 0x80000000U | board.stream);
    printf("NativeUsbDebug: SID=%x private identity CB=%u DMA=%llx bytes=%x\n", board.stream, bank,
           u.pa, DMA_SIZE);
    return read_reg(u.smmu, 0xc00 + 4 * slot) == bank;
}

static bool stop_controller(void)
{
    wr(DEVTEN, 0);
    /* DWC3 must retire active endpoints and their command events before halt.
     * END does not release DMA for reuse; start_controller also completes reset. */
    stop_transfers();
    wr(DCTL, rd(DCTL) & ~(RUN | KEEP_CONNECT));
    for (unsigned i = 0; i < 500; ++i) {
        unsigned pending = rd(GEVNTCOUNT) & 0xffff;
        if (pending) {
            wr(GEVNTCOUNT, pending);
        }
        if (rd(DSTS) & HALTED) {
            return true;
        }
        usb_delay(1000);
    }
    return (rd(DSTS) & HALTED) != 0;
}

static bool start_controller(void)
{
    printf("NativeUsbDebug: sc enter DCTL=%08x DSTS=%08x\n", rd(DCTL), rd(DSTS));
    if (!stop_controller()) {
        /* The SM7325 gadget driver also uses device core reset after halt times
         * out. DMA remains untouched until reset completes and HALTED is set. */
        fail("controller halt timeout; resetting core");
    }
    if (CTRL_SOFT_RESET) {
        printf("NativeUsbDebug: sc halted, writing reset\n");
        wr(DCTL, (rd(DCTL) & ~(RUN | KEEP_CONNECT)) | RESET);
        printf("NativeUsbDebug: sc reset written\n");
        for (unsigned i = 0; i < 500 && (rd(DCTL) & RESET); ++i) {
            usb_delay(1000);
        }
        if ((rd(DCTL) & RESET) || !(rd(DSTS) & HALTED)) {
            printf("NativeUsbDebug: reset incomplete DCTL=%08x DSTS=%08x\n", rd(DCTL), rd(DSTS));
            fail("controller reset timeout");
            return false;
        }
        /* The board's DWC3 driver requires a 50 ms PHY synchronization interval. */
        printf("NativeUsbDebug: sc reset polled DCTL=%08x DSTS=%08x\n", rd(DCTL), rd(DSTS));
        printf("NativeUsbDebug: sc A t=%llu\n", (unsigned long long)mach_absolute_time());
        usb_delay(1000);
        printf("NativeUsbDebug: sc B t=%llu\n", (unsigned long long)mach_absolute_time());
        usb_delay(50000);
        printf("NativeUsbDebug: sc C t=%llu phy delay done\n",
               (unsigned long long)mach_absolute_time());
    } else {
        printf("NativeUsbDebug: sc keeps firmware state DCTL=%08x DSTS=%08x\n", rd(DCTL), rd(DSTS));
    }
    /* The reset completes before any memory referenced by old TRBs is reused. */
    u.failed = false;
    memset((void *)u.dma, 0, DMA_SIZE);
    memset(u.busy, 0, sizeof(u.busy));
    memset(u.resource, 0, sizeof(u.resource));
    u.pos = 0;
    u.mps = 512;
    u.configured = u.dtr = u.notify = u.reconnect = false;
    u.command_n = 0;
    u.command_overflow = false;
    sync_dma(0, DMA_SIZE);
    printf("NativeUsbDebug: sc cleared, programming events\n");
    /* TX FIFO table: bit16+ is the FIFO start address, low 16 bits the depth in entries. A depth
     * of 0 for FIFO 0 would explain a control-IN TRB that retires without any data. */
    printf("NativeUsbDebug: fifo tx0=%08x tx1=%08x rx0=%08x\n", rd(GTXFIFOSIZ(0)),
           rd(GTXFIFOSIZ(1)), rd(GRXFIFOSIZ));
    wr(GEVNTADRLO, (uint32_t)u.pa);
    wr(GEVNTADRHI, (uint32_t)(u.pa >> 32));
    /* Only EVBUFLEN belongs in GEVNTSIZ; bit 31 is reserved in the DWC3 spec and setting it can
     * leave the ring dead, which is consistent with EVTCNT never moving. */
    wr(GEVNTSIZ, EVENT_SIZE);
    wr(GEVNTCOUNT, rd(GEVNTCOUNT) & 0xffff);
    printf("NativeUsbDebug: evtbuf want=%llx got=%08x%08x size=%08x\n",
           (unsigned long long)u.pa, rd(GEVNTADRHI), rd(GEVNTADRLO), rd(GEVNTSIZ));
    wr(DCFG, rd(DCFG) & ~(7U | (127U << 3)));
    {
        /* Endpoint 0 is the control OUT half and endpoint 1 is its IN half; both must be
         * configured and given a transfer resource here, or STARTTRANSFER on them is refused with
         * an endpoint command status error. */
        int r0 = epcmd(0, START_CONFIG, 0, 0, 0);
        int r1 = epcmd(0, SET_CONFIG, 64U << 3, (1U << 8) | (1U << 10), 0);
        int r2 = epcmd(0, SET_RESOURCE, 1, 0, 0);
        int r3 = epcmd(1, SET_CONFIG, 64U << 3, (1U << 8) | (1U << 10) | (1U << 25), 0);
        int r4 = epcmd(1, SET_RESOURCE, 1, 0, 0);
        printf("NativeUsbDebug: epcmd %d %d %d %d %d\n", r0, r1, r2, r3, r4);
        if (r0 || r1 || r2 || r3 || r4) {
            return false;
        }
    }
    wr(DALEPENA, 3);
    setup_arm();
    if (u.failed) {
        printf("NativeUsbDebug: setup_arm failed last=%s\n", u.last_failure ? u.last_failure : "-");
        return false;
    }
    wr(DEVTEN, 7 | (1U << 9) | (1U << 11));
    wr(DCTL, rd(DCTL) | RUN);
    ++u.reset_count;
    printf("NativeUsbDebug: ctrl up DCTL=%08x DSTS=%08x DEVTEN=%08x EVTSIZ=%08x EVTCNT=%08x\n",
           rd(DCTL), rd(DSTS), rd(DEVTEN), rd(GEVNTSIZ), rd(GEVNTCOUNT) & 0xffff);
    return true;
}

static void poll_events(void)
{
    unsigned count = rd(GEVNTCOUNT) & 0xffff;
    if (count > EVENT_SIZE || (count & 3)) {
        fail("event ring size/alignment");
        return;
    }
    if (panicking && count > 64) {
        count = 64;
    }
    if (count) {
        sync_dma(EVENTS, EVENT_SIZE);
        unsigned consumed = 0;
        while (consumed < count && !u.failed && !u.reconnect) {
            uint32_t e = *(volatile uint32_t *)(u.dma + u.pos);
            u.pos = (u.pos + 4) % EVENT_SIZE;
            consumed += 4;
            ++u.events;
            event(e);
        }
        wr(GEVNTCOUNT, consumed);
    }
    if (!u.reconnect) {
        transmit();
        network_poll();
    }
}

/* A control phase that stays armed for hundreds of milliseconds is dead: the host has given up on
 * that enumeration. Cycling the controller drops and re-raises the pull-up, which makes the host
 * start over - at a moment when the rest of the boot (UFS SMMU handoff in particular) has settled. */
static bool control_stalled(void)
{
    static unsigned ticks;
    if ((u.phase == DATA_PHASE || u.phase == WAIT2 || u.phase == WAIT3) &&
        (u.busy[0] || u.busy[1])) {
        if (++ticks >= 400u) {
            ticks = 0;
            return true;
        }
    } else {
        ticks = 0;
    }
    return false;
}

/* USB servicing runs from a timer-driven thread_call rather than from the poll thread's own wait.
 * The thread's block never wakes this early in boot (the timebase-derived deadline is not honoured),
 * so it services exactly one round of events and then parks for good - which the host sees as a
 * device that answers the first request and then goes silent. Thread calls are driven by the timer
 * subsystem, so they keep running. Two call objects ping-pong so neither is re-entered from its own
 * callback. */
static thread_call_t poll_calls[2];
/* How long the polling thread answers the host back-to-back before it falls back to the (unreliable)
 * blocking wait. Boot arg native-usb-window=<seconds>.
 *
 * This used to be an iteration count ("~250k per second"), and the count was wrong by an order of
 * magnitude: 150000000 iterations closed the window after about six minutes no matter what the boot
 * argument said, so a 1800 s request still went silent in the middle of a boot. A wall clock
 * deadline is exact and independent of how fast the loop happens to run. */
static uint64_t window_deadline;

static void usb_poll_call(thread_call_param_t p0, thread_call_param_t p1 __unused);

static void usb_poll_rearm(unsigned index)
{
    uint64_t tick = 0;
    nanoseconds_to_absolutetime((uint64_t)(timer_ms > 0 ? timer_ms : 1) * 1000000ull, &tick);
    thread_call_enter1_delayed(poll_calls[index ^ 1], NULL, mach_absolute_time() + tick);
}

static void usb_poll_call(thread_call_param_t p0, thread_call_param_t p1 __unused)
{
    unsigned index = (unsigned)(uintptr_t)p0;
    /* Nothing in this callback may print, allocate or sleep: a console write from here can block on
     * the ring lock and the chain then never re-arms. The console thread reports this counter. */
    u.timer_ticks++;
    if (ready && os_atomic_cmpxchg(&controller_owner, 0, 1, acquire)) {
        if (!u.failed && !u.reconnect) {
            /* Poll silently: see the note above. */
            bool was = panicking;
            panicking = true;
            poll_events();
            if (!u.failed && !u.reconnect && control_stalled()) {
                (void)start_controller();
            }
            panicking = was;
        }
        os_atomic_store(&controller_owner, 0, release);
    }
    if (ready) {
        usb_poll_rearm(index);
    }
}

/* sheng-timer-probe: one-shot delayed thread_calls, reported by the heartbeat.  They must fire
 * without anybody waking them; if the counters stay 0 the port's deadline machinery is still dead,
 * which is what blocks APFS's read-write transaction flush. */
static volatile unsigned t733_timer_probe_fired;
/* The probe is deliberately one-shot twice, not a continuous tick: a self-rearming 100 ms call made
 * the next boot stall even before the Data mount (payload 2b13d070, probe counts in bursts). */
static void
t733TimerTick(void *param0, wait_result_t param1)
{
	(void) param0;
	(void) param1;
	__atomic_add_fetch(&t733_timer_probe_fired, 1U, __ATOMIC_RELAXED);
}

static void
t733TimerProbeArm(void)
{
	int on = 0;
	static unsigned armed;
	if (armed || !PE_parse_boot_argn("sheng-timer-probe", &on, sizeof(on)) || !on) {
		return;
	}
	armed = 1;
	/* Two one-shot delayed calls: enough to prove and prime the deadline path, without the load a
	 * continuous tick added. */
	for (unsigned n = 1; n <= 2; ++n) {
		uint64_t deadline = 0;
		clock_interval_to_deadline(n == 1 ? 100 : 1500, kMillisecondScale, &deadline);
		thread_call_t call = thread_call_allocate(t733TimerTick, (void *)(uintptr_t) n);
		if (call) {
			thread_call_enter_delayed(call, deadline);
		}
	}
	printf("T733 TIMER: armed delayed thread_calls at 100 ms and 1500 ms\n");
}

/* Not exposed to IOKit headers with this SDK; declared here as elsewhere in this driver. */
extern kern_return_t kernel_thread_start_priority(void (*)(void *, wait_result_t), void *, integer_t, thread_t *);
/* thread_setrun processor choices, counters live in osfmk/kern/sched_prim.c. */
extern volatile uint64_t native_handoff_attempt;
extern volatile uint64_t native_handoff_pulled;
extern volatile uint64_t native_dispatch_runnable;
extern volatile uint64_t native_dispatch_wait;
extern volatile uint64_t native_unblock_rerun;
extern volatile uint64_t native_unblock_fixed;
extern volatile uint64_t native_unblock_stale;
extern volatile uint64_t native_ipi_action_total;
extern volatile uint64_t native_ipi_action_idle;
extern volatile uint64_t native_ipi_action_none_idle;
extern volatile uint64_t native_ipi_perform_total;
extern volatile uint64_t native_setrun_total;
extern volatile uint64_t native_setrun_cpu[8];
extern volatile uint64_t native_setrun_idle[8];
extern volatile uint64_t native_setrun_nopreempt[8];
extern volatile uint64_t native_setrun_missed;
extern volatile uint64_t native_setrun_idlemap;
extern volatile uint64_t native_setrun_primap;
extern volatile uint64_t native_setrun_recmap;
extern volatile uint64_t native_setrun_thrmap;

static void usb_thread(void *arg __unused, wait_result_t result __unused)
{
    unsigned reported_generation = 0;
    bool reported_link = false;
    unsigned alive_spins __unused = 0;
    printf("NativeUsbDebug: thread entered\n");
    unsigned recovery_spins = 0;
    if (native_usb_net_start) {
        native_usb_net_start();
    }

    for (;;) {
        /* Fairness (2026-11-10): this loop never blocks and a kernel thread outranks every user
         * thread, so without an explicit yield it owns its CPU and leaves launchd's pri-46 threads
         * queued there forever (19:38 boot: 7 cores idle, cpu7 running this thread). Yielding a few
         * hundred times a second costs nothing on a poll loop and lets the queue drain. */
        /* Heartbeat once a second: proves whether this polling thread keeps running. A thread that
         * stops after its first pass is a device that silently stops answering the host, which is
         * exactly the symptom the panic path masks by polling in a tight loop. */
        {
            static unsigned heartbeats;
            static uint64_t last_ns;
            /* G0 (2026-11-09): one-shot timer bring-up from the thread that already owns the console.
             * It is the same call the `tick` command makes, and it is what makes thread_call
             * deadlines fire at all (the heartbeat below reports timer= from that machinery). */
            static unsigned g0_armed;
            if (!g0_armed) {
                g0_armed = 1;
                t733TimerProbeArm();
                const unsigned long long before = armcpu_timer_interrupts;
                uint32_t g0_ready = armcpu_gic_late_bringup ? armcpu_gic_late_bringup(1) : 91;
                /* A plain 100 ms spin so the counter is read after the tick had ten chances to land.
                 * Nothing here may sleep: IOSleep is the very thing the timer has to make work. */
                uint64_t spin = 0;
                nanoseconds_to_absolutetime(100000000ull, &spin);
                const uint64_t until = mach_absolute_time() + spin;
                while (mach_absolute_time() < until) {
                    __asm__ volatile ("nop" ::: "memory");
                }
                printf("T733 IRQ: g0 timer ready=%u ticks_before=%llu ticks_after=%llu\n",
                       (unsigned)g0_ready, before, (unsigned long long)armcpu_timer_interrupts);
            }
            uint64_t now_ns = 0;
            absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
            /* One line a minute forever: after the first twelve seconds this is the only sign that
             * the polling loop is still alive, and it is what makes a 24 h window checkable. */
            const bool minute_tick = (last_ns != 0 && now_ns - last_ns >= 60000000000ull);
            /* Mount watchdog (see patch-mount-watchdog.py). Armed only while mount() is in flight
             * and the timebase is sane, so it can never fire during early bring-up. */
            if (!panicking && now_ns > 1000000000ull &&
                __atomic_load_n(&native_owner_mount_started, __ATOMIC_RELAXED) &&
                !__atomic_load_n(&native_owner_mount_finished, __ATOMIC_RELAXED)) {
                static uint64_t mount_arm_ns;
                static uint32_t mount_reset_issued;
                if (mount_arm_ns == 0) {
                    mount_arm_ns = now_ns;
                } else if (now_ns - mount_arm_ns >= 900000000000ull && !mount_reset_issued) {
                    mount_reset_issued = 1;
                    printf("NativeUsbDebug: mount did not return in 900s; resetting the SoC to "
                           "retry the boot\n");
                    native_soc_reset();
                }
            }

            if ((heartbeats < 4 || minute_tick) && (last_ns == 0 || now_ns - last_ns >= 1000000000ull)) {
                last_ns = now_ns;
                ++heartbeats;
                if (heartbeats == 1 && !panicking)
                    printf("T733 build: %s %s pmap-nolock\n", __DATE__, __TIME__);
                if (heartbeats == 2)
                    printf("T733 fb: va=%016llx flags=%x drops=%u\n",
                        (unsigned long long)t733_vc_baseaddr(), t733_fb_mapping_mode(), t733_vc_drop_count());
                if ((heartbeats % 10) == 0)
                    printf("T733 vc: drops=%u\n", t733_vc_drop_count());
                if (heartbeats == 3)
                    printf("T733 con: ring_waits=%llu\n", (unsigned long long)t733_console_wait_count());
                if (!panicking)
                    printf("NativeUsbDebug: hw ipi unmatched=%llu last=0x%llx aff=%llx,%llx,%llx,%llx,%llx,%llx,%llx,%llx\n",
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_unmatched, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_unmatched_mpidr, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[0], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[1], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[2], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[3], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[4], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[5], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[6], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_first_affinity[7], __ATOMIC_RELAXED));
                if (!panicking)
                    printf("NativeUsbDebug: hw ipi pended=%llu recv=%llu per=0:%llu,1:%llu,2:%llu,3:%llu,4:%llu,5:%llu,6:%llu,7:%llu\n",
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_interrupts, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[0], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[1], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[2], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[3], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[4], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[5], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[6], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&armcpu_ipi_pended_cpu[7], __ATOMIC_RELAXED));
                if (!panicking)
                    printf("NativeUsbDebug: core timer=0:%u,1:%u,2:%u,3:%u,4:%u,5:%u,6:%u,7:%u sgi=0:%u,1:%u,2:%u,3:%u,4:%u,5:%u,6:%u,7:%u\n",
                           (unsigned)__atomic_load_n(&armcpu_core_timer[0], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[1], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[2], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[3], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[4], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[5], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[6], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_timer[7], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[0], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[1], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[2], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[3], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[4], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[5], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[6], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&armcpu_core_sgi[7], __ATOMIC_RELAXED));
                if (heartbeats == 14 || heartbeats == 20 || heartbeats == 26) {
                    native_probe_cpus();
                    native_probe_all_threads();
                }
                if (!panicking)
                    printf("NativeUsbDebug: hb %u events=%u evtcnt=%u phase=%d busy0=%d busy1=%d "
                           "owner=%u timer=%llu probe=%u\n",
                           heartbeats, u.events, rd(GEVNTCOUNT) & 0xffff, (int)u.phase,
                           (int)u.busy[0], (int)u.busy[1],
                           (unsigned)os_atomic_load(&controller_owner, relaxed),
                           (unsigned long long)u.timer_ticks,
                           (unsigned)__atomic_load_n(&t733_timer_probe_fired, __ATOMIC_RELAXED));
                if (!panicking)
                    printf("NativeUsbDebug: io reads=%llu writes=%llu\n",
                           (unsigned long long)__atomic_load_n(&native_ufs_block_reads, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_ufs_block_writes, __ATOMIC_RELAXED));
                if (!panicking)
                    native_ufs_report_queue ();
                if (!panicking)
                    printf("NativeUsbDebug: park calls=%llu returns=%llu wait_result=%u\n",
                           (unsigned long long)__atomic_load_n(&native_wq_park_calls, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_wq_park_returns, __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_wq_park_wait_result, __ATOMIC_RELAXED));
                if (!panicking)
                    printf("NativeUsbDebug: workq opt=%u err=%d total=%llu\n",
                           (unsigned)__atomic_load_n(&native_last_workq_options, __ATOMIC_RELAXED),
                           (int)__atomic_load_n(&native_last_workq_error, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_workq_total, __ATOMIC_RELAXED));
                if (!panicking)
                    printf("NativeUsbDebug: syscall last=%u pid=%u total=%llu\n",
                           (unsigned)__atomic_load_n(&native_last_syscall_code, __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_last_syscall_pid, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_syscall_total, __ATOMIC_RELAXED));
                if (!panicking)
                    if (heartbeats == 12 || heartbeats == 20 || heartbeats == 40 || minute_tick) {
			native_owner_mount_stack_dump(); /* UNIXNU 2026-11-15: dump even after the mount finished */
		}
		if (heartbeats == 12 || minute_tick)
                    for (unsigned c = 0; c < 8; c += 4) {
                        printf("NativeUsbDebug: pc %u=%llx/%x/%u/%llu %u=%llx/%x/%u/%llu "
                               "%u=%llx/%x/%u/%llu %u=%llx/%x/%u/%llu\n",
                               c + 0,
                               (unsigned long long)__atomic_load_n(&armcpu_sample_pc[c + 0], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_el[c + 0], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_tid[c + 0], __ATOMIC_RELAXED),
                               (unsigned long long)__atomic_load_n(&armcpu_sample_same[c + 0], __ATOMIC_RELAXED),
                               c + 1,
                               (unsigned long long)__atomic_load_n(&armcpu_sample_pc[c + 1], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_el[c + 1], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_tid[c + 1], __ATOMIC_RELAXED),
                               (unsigned long long)__atomic_load_n(&armcpu_sample_same[c + 1], __ATOMIC_RELAXED),
                               c + 2,
                               (unsigned long long)__atomic_load_n(&armcpu_sample_pc[c + 2], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_el[c + 2], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_tid[c + 2], __ATOMIC_RELAXED),
                               (unsigned long long)__atomic_load_n(&armcpu_sample_same[c + 2], __ATOMIC_RELAXED),
                               c + 3,
                               (unsigned long long)__atomic_load_n(&armcpu_sample_pc[c + 3], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_el[c + 3], __ATOMIC_RELAXED),
                               (unsigned)__atomic_load_n(&armcpu_sample_tid[c + 3], __ATOMIC_RELAXED),
                               (unsigned long long)__atomic_load_n(&armcpu_sample_same[c + 3], __ATOMIC_RELAXED));
                    }
                if (!panicking && (heartbeats == 12 || minute_tick))
                    printf("NativeUsbDebug: pids p0=%u:%u:%llu p1=%u:%u:%llu p2=%u:%u:%llu "
                           "p3=%u:%u:%llu p4=%u:%u:%llu p5=%u:%u:%llu\n",
                           (unsigned)__atomic_load_n(&native_pid_table_pid[0], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[0], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[0], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_pid[1], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[1], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[1], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_pid[2], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[2], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[2], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_pid[3], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[3], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[3], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_pid[4], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[4], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[4], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_pid[5], __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_pid_table_code[5], __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_pid_table_count[5], __ATOMIC_RELAXED));
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    /* Oldest to newest: ring slot n holds call (seq - 24 + n). Eight per line keeps
                     * every printf under 200 bytes, which matters because the console ring is the
                     * only channel left once the boot stops. */
                    const uint64_t seq = __atomic_load_n(&native_syscall_ring_seq, __ATOMIC_RELAXED);
                    printf("NativeUsbDebug: ring seq=%llu\n", (unsigned long long)seq);
                    for (unsigned base = 0; base < 24; base += 8) {
                        if (seq <= 24 && base >= (unsigned)seq) {
                            break;
                        }
                        printf("NativeUsbDebug: ring %u-%u:"
                               " %u:%u %u:%u %u:%u %u:%u %u:%u %u:%u %u:%u %u:%u\n",
                               base, base + 7,
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 0) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 0) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 1) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 1) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 2) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 2) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 3) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 3) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 4) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 4) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 5) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 5) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 6) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 6) % 24],
                               (unsigned)native_syscall_ring_code[((seq > 24 ? seq - 24 : 0) + base + 7) % 24],
                               (unsigned)native_syscall_ring_pid[((seq > 24 ? seq - 24 : 0) + base + 7) % 24]);
                    }
                }
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    /* Only entries that were used: an unused slot is tid 0. Eight tids per line. */
                    printf("NativeUsbDebug: tids\n");
                    for (unsigned base = 0; base < 32; base += 8) {
                        printf("NativeUsbDebug: tid %u-%u:"
                               " %llu:%u:%llu %llu:%u:%llu %llu:%u:%llu %llu:%u:%llu"
                               " %llu:%u:%llu %llu:%u:%llu %llu:%u:%llu %llu:%u:%llu\n",
                               base, base + 7,
                               (unsigned long long)native_tid_table_tid[base + 0],
                               (unsigned)native_tid_table_code[base + 0],
                               (unsigned long long)native_tid_table_count[base + 0],
                               (unsigned long long)native_tid_table_tid[base + 1],
                               (unsigned)native_tid_table_code[base + 1],
                               (unsigned long long)native_tid_table_count[base + 1],
                               (unsigned long long)native_tid_table_tid[base + 2],
                               (unsigned)native_tid_table_code[base + 2],
                               (unsigned long long)native_tid_table_count[base + 2],
                               (unsigned long long)native_tid_table_tid[base + 3],
                               (unsigned)native_tid_table_code[base + 3],
                               (unsigned long long)native_tid_table_count[base + 3],
                               (unsigned long long)native_tid_table_tid[base + 4],
                               (unsigned)native_tid_table_code[base + 4],
                               (unsigned long long)native_tid_table_count[base + 4],
                               (unsigned long long)native_tid_table_tid[base + 5],
                               (unsigned)native_tid_table_code[base + 5],
                               (unsigned long long)native_tid_table_count[base + 5],
                               (unsigned long long)native_tid_table_tid[base + 6],
                               (unsigned)native_tid_table_code[base + 6],
                               (unsigned long long)native_tid_table_count[base + 6],
                               (unsigned long long)native_tid_table_tid[base + 7],
                               (unsigned)native_tid_table_code[base + 7],
                               (unsigned long long)native_tid_table_count[base + 7]);
                    }
                }
                if (!panicking)
                    printf("NativeUsbDebug: exit pid=%u stage=%u mounttid=%u\n",
                           (unsigned)__atomic_load_n(&native_exit_pid, __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_exit_stage, __ATOMIC_RELAXED),
                           (unsigned)__atomic_load_n(&native_owner_mount_thread_tid, __ATOMIC_RELAXED));
                if (!panicking) {
                    const uint64_t fseq = __atomic_load_n(&native_fail_seq, __ATOMIC_RELAXED);
                    const unsigned s1 = (unsigned)(((fseq >= 1) ? fseq - 1 : 0) % 24);
                    const unsigned s2 = (unsigned)(((fseq >= 2) ? fseq - 2 : 0) % 24);
                    const unsigned s3 = (unsigned)(((fseq >= 3) ? fseq - 3 : 0) % 24);
                    const unsigned s4 = (unsigned)(((fseq >= 4) ? fseq - 4 : 0) % 24);
                    printf("NativeUsbDebug: fail seq=%llu %u:%u:%u %u:%u:%u %u:%u:%u %u:%u:%u\n",
                           (unsigned long long)fseq,
                           (unsigned)native_fail_code[s1], (unsigned)native_fail_pid[s1],
                           (unsigned)native_fail_err[s1],
                           (unsigned)native_fail_code[s2], (unsigned)native_fail_pid[s2],
                           (unsigned)native_fail_err[s2],
                           (unsigned)native_fail_code[s3], (unsigned)native_fail_pid[s3],
                           (unsigned)native_fail_err[s3],
                           (unsigned)native_fail_code[s4], (unsigned)native_fail_pid[s4],
                           (unsigned)native_fail_err[s4]);
                }
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    /* Newest eight failing syscalls with their paths. */
                    for (unsigned n = 1; n <= 8; n++) {
                        const uint64_t fseq2 = __atomic_load_n(&native_fail_seq, __ATOMIC_RELAXED);
                        const uint64_t at = (fseq2 >= n) ? (fseq2 - n) : 0;
                        const unsigned slot = (unsigned)(at % 24);
                        if (native_fail_code[slot] == 0) {
                            continue;
                        }
                        printf("NativeFail: c=%u pid=%u err=%u\n",
                            (unsigned)native_fail_code[slot], (unsigned)native_fail_pid[slot],
                            (unsigned)native_fail_err[slot]);
                    }
                }
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    printf("NativeUsbDebug: targs %llu:%u:%llx:%llx %llu:%u:%llx:%llx "
                           "%llu:%u:%llx:%llx %llu:%u:%llx:%llx\n",
                           (unsigned long long)native_tid_table_tid[0],
                           (unsigned)native_tid_table_code[0],
                           (unsigned long long)native_tid_table_arg0[0],
                           (unsigned long long)native_tid_table_arg1[0],
                           (unsigned long long)native_tid_table_tid[1],
                           (unsigned)native_tid_table_code[1],
                           (unsigned long long)native_tid_table_arg0[1],
                           (unsigned long long)native_tid_table_arg1[1],
                           (unsigned long long)native_tid_table_tid[2],
                           (unsigned)native_tid_table_code[2],
                           (unsigned long long)native_tid_table_arg0[2],
                           (unsigned long long)native_tid_table_arg1[2],
                           (unsigned long long)native_tid_table_tid[3],
                           (unsigned)native_tid_table_code[3],
                           (unsigned long long)native_tid_table_arg0[3],
                           (unsigned long long)native_tid_table_arg1[3]);
                }
                if (!panicking && (heartbeats == 12 || minute_tick) && native_usb_net_dump_stats) {
                    native_usb_net_dump_stats ();
                }
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    const uint64_t nseq = __atomic_load_n(&native_namei_seq, __ATOMIC_RELAXED);
                    for (unsigned n = 1; n <= 6; n++) {
                        const uint64_t at = (nseq >= n) ? (nseq - n) : 0;
                        const unsigned slot = (unsigned)(at % 12);
                        printf("NativeNamei: pid=%d err=%d path=%s\n",
                            (int)native_namei_pid[slot], (int)native_namei_error[slot],
                            (const char *)native_namei_path[slot]);
                    }
                }
                if (!panicking && (heartbeats == 12 || minute_tick)) {
                    printf("NativeDispatch: runnable=%llu wait=%llu handoff=%llu pulled=%llu\n",
                           (unsigned long long)__atomic_load_n(&native_dispatch_runnable, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_dispatch_wait, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_handoff_attempt, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_handoff_pulled, __ATOMIC_RELAXED));
                    printf("NativeUnblock: rerun=%llu stale=%llu fixed=%llu\n",
                           (unsigned long long)__atomic_load_n(&native_unblock_rerun, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_unblock_stale, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_unblock_fixed, __ATOMIC_RELAXED));
                    printf("NativeIpi: action=%llu idle=%llu none_idle=%llu perform=%llu\n",
                           (unsigned long long)__atomic_load_n(&native_ipi_action_total, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_ipi_action_idle, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_ipi_action_none_idle, __ATOMIC_RELAXED),
                           (unsigned long long)__atomic_load_n(&native_ipi_perform_total, __ATOMIC_RELAXED));
                    printf("NativeSetrun: total=%llu miss=%llu idlemap=%016llx prim=%016llx rec=%016llx thr=%016llx\n",
                        (unsigned long long)native_setrun_total,
                        (unsigned long long)native_setrun_missed,
                        (unsigned long long)native_setrun_idlemap, (unsigned long long)native_setrun_primap,
                        (unsigned long long)native_setrun_recmap, (unsigned long long)native_setrun_thrmap);
                    printf("NativeSetrun2: enq=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu\n",
                    (unsigned long long)native_setrun_cpu[0],
                    (unsigned long long)native_setrun_cpu[1],
                    (unsigned long long)native_setrun_cpu[2],
                    (unsigned long long)native_setrun_cpu[3],
                    (unsigned long long)native_setrun_cpu[4],
                    (unsigned long long)native_setrun_cpu[5],
                    (unsigned long long)native_setrun_cpu[6],
                    (unsigned long long)native_setrun_cpu[7]);
                    printf("NativeSetrun3: idle=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu nopre=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu\n",
                        (unsigned long long)native_setrun_idle[0], (unsigned long long)native_setrun_idle[1], (unsigned long long)native_setrun_idle[2], (unsigned long long)native_setrun_idle[3], (unsigned long long)native_setrun_idle[4], (unsigned long long)native_setrun_idle[5], (unsigned long long)native_setrun_idle[6], (unsigned long long)native_setrun_idle[7],
                        (unsigned long long)native_setrun_nopreempt[0], (unsigned long long)native_setrun_nopreempt[1], (unsigned long long)native_setrun_nopreempt[2], (unsigned long long)native_setrun_nopreempt[3], (unsigned long long)native_setrun_nopreempt[4], (unsigned long long)native_setrun_nopreempt[5], (unsigned long long)native_setrun_nopreempt[6], (unsigned long long)native_setrun_nopreempt[7]);
                }
                if (!panicking && (heartbeats == 12 || minute_tick))
                    native_owner_thread_dump ();
                /* UNIXNU 2026-11-14: fire on "userland never started" alone. A wedged boot can
                 * hang before the mount flag is ever set, and a NULL mount thread only prints one
                 * explanatory line. */
                if (!panicking && !__atomic_load_n(&native_owner_mount_finished, __ATOMIC_RELAXED) &&
                    (heartbeats == 12 || minute_tick)) {
                    native_owner_mount_stack_dump ();
                }
            }
        }
        /* There used to be a "safety ring dump" here, firing after four million loop iterations to
         * park the console ring early. It is gone: while the polling window is wide open the loop
         * reaches that count within seconds, long before NativeUfs is ready, and the dump then
         * faults inside miscRing() -> hostScsiDir() and panics the kernel. The UFS path parks the
         * ring on its own, so the fallback only ever hurt. */
        if (os_atomic_cmpxchg(&controller_owner, 0, 1, acquire)) {
            if (!u.failed && !u.reconnect) {
                poll_events();
                if (!u.failed && !u.reconnect && control_stalled()) {
                    printf("NativeUsbDebug: control phase stalled phase=%d busy0=%d busy1=%d; "
                           "cycling the controller for a fresh enumeration\n",
                           (int)u.phase, (int)u.busy[0], (int)u.busy[1]);
                    (void)start_controller();
                }
            } else if (!panicking) {
                /* Recovery must not consult the timebase: clock_interval_to_deadline() is
                 * meaningless before the timebase is usable, so the deadline was never reached and
                 * a bus reset during enumeration left the device half-configured. Pace the retries
                 * by loop iterations instead. */
                if (++recovery_spins >= 200000u) {
                    recovery_spins = 0;
                    ++u.recovery_attempts;
                    if (start_controller()) {
                        printf("NativeUsbDebug: controller restarted attempt=%llu; waiting for host enumeration\n",
                               u.recovery_attempts);
                    }
                }
            }
            os_atomic_store(&controller_owner, 0, release);
        }
        if (!panicking && native_usb_net_set_link) {
            unsigned generation = os_atomic_load(&net_queue.generation, acquire);
            bool link = os_atomic_load(&net_queue.link, acquire) != 0;
            if (generation != reported_generation && reported_link) {
                native_usb_net_set_link(0);
                reported_link = false;
            }
            if (link != reported_link) {
                native_usb_net_set_link(link);
                reported_link = link;
            }
            reported_generation = generation;
        }
        if (network_requested && !panicking) {
            network_requested = false;
            printf("T733 ECM: alt=%u filter=%x tx=%llu rx=%llu dropped=%llu\n",
                   u.net_alt, u.net_filter, u.net_tx_frames, u.net_rx_frames, u.net_dropped);
            if (native_usb_net_dump_stats) {
                native_usb_net_dump_stats();
            }
        }
        if (tasks_requested && !panicking) {
            tasks_requested = false;
            native_usb_tasks_snapshot(tasks_process_name);
        }
        if (cpus_requested && !panicking) {
            cpus_requested = false;
            if (armcpu_dump_smp) {
                armcpu_dump_smp();
            } else {
                printf("T733 CPUS: ArmCpu diagnostics unavailable\n");
            }
        }
        if (ufs_requested && !panicking) {
            ufs_requested = false;
            if (native_ufs_dump_stats) {
                native_ufs_dump_stats();
            } else {
                printf("T733 UFS: NativeUfs diagnostics unavailable\n");
            }
            if (native_ram_block_dump_stats) {
                native_ram_block_dump_stats();
            }
        }
        {
            /* Only the console thread prints; any tick that shows up here came through the GIC. */
            static uint64_t reported;
            uint64_t now = spi_probe_ticks;
            if (now != reported) {
                reported = now;
                printf("NativeUsbDebug: spi probe ticks=%llu\n", (unsigned long long)now);
            }
        }
        if (media_requested && !panicking) {
            media_requested = false;
            if (native_ufs_debug_dump_media) {
                native_ufs_debug_dump_media();
            } else {
                printf("T733 MEDIA: NativeUfs media dump unavailable\n");
            }
        }
        if (gpio_requested && !panicking) {
            gpio_requested = false;
            if (t733_tlmm_dump_stats) {
                t733_tlmm_dump_stats();
            } else {
                printf("T733 GPIO: TLMM diagnostics unavailable\n");
            }
            if (t733_pmic_keys_dump) {
                t733_pmic_keys_dump();
            }
        }
        if (dvfs_requested && !panicking) {
            dvfs_requested = false;
            if (t733_cpu_power_dump_stats) {
                t733_cpu_power_dump_stats();
            } else {
                printf("T733 DVFS: CPU power driver unavailable\n");
            }
        }
        if (display_requested && !panicking) {
            display_requested = false;
            if (t733_display_dump) {
                t733_display_dump();
            }
        }
        if (gpu_requested && !panicking) {
            gpu_requested = false;
            if (native_adreno_metal_dump_stats) {
                native_adreno_metal_dump_stats();
            } else {
                printf("T733 GPU: Metal diagnostics unavailable\n");
            }
        }
        if (gpu_profile_start_requested && !panicking) {
            gpu_profile_start_requested = false;
            if (native_adreno_gpu_profile_start) {
                uint32_t status = native_adreno_gpu_profile_start(20000);
                printf("T733 GPU: capture start status=0x%x\n", status);
            } else {
                printf("T733 GPU: hardware capture unavailable\n");
            }
        }
        if (gpu_profile_stop_requested && !panicking) {
            gpu_profile_stop_requested = false;
            if (native_adreno_gpu_profile_stop) {
                native_adreno_gpu_profile_stop();
            }
        }
        if (gpu_profile_dump_requested && !panicking) {
            gpu_profile_dump_requested = false;
            if (native_adreno_gpu_profile_dump) {
                native_adreno_gpu_profile_dump();
            } else {
                printf("T733 GPU: hardware capture unavailable\n");
            }
        }
        /* Poll back-to-back for a while: a blocking wait parks this thread for good at this stage
         * of boot, and then nothing answers the host. The window length is a boot argument
         * (native-usb-window=<seconds>, default 8) so a debugging session can hold the console up
         * long enough for the host to open the port and read the ring; about 250k iterations per
         * second at 200 yields each. */
        if (mach_absolute_time() < window_deadline) {
            static bool window_opened;
            if (!window_opened && !panicking) {
                window_opened = true;
                printf("NativeUsbDebug: polling window open until %llu\n",
                       (unsigned long long) window_deadline);
            }
            for (unsigned pause = 0; pause < 200; pause++) {
                __asm__ volatile("yield");
            }
        } else {
            static bool window_closed;
            if (!window_closed && !panicking) {
                window_closed = true;
                printf("NativeUsbDebug: polling window closed events=%u phase=%d\n", u.events,
                       (int)u.phase);
            }
            uint64_t tick = 0;
            nanoseconds_to_absolutetime(1000000ull, &tick);
            if (assert_wait_deadline(&u.sleep_channel, THREAD_UNINT,
                                     mach_absolute_time() + tick) == THREAD_WAITING) {
                thread_block(THREAD_CONTINUE_NULL);
            }
        }
    }
}

void native_usb_debug_panic(const char *message, unsigned long caller)
{
    extern void native_boot_log_panic(const char *, unsigned long) __attribute__((weak_import));
    if (native_boot_log_panic) {
        native_boot_log_panic(message, caller);
    }
    char line[640];
    int length = snprintf(line, sizeof(line), "\nT733 PANIC caller=%lx: %s\n", caller,
                          message ? message : "(no message)");
    native_usb_log_append(line, length < (int)sizeof(line) ? length : (int)sizeof(line) - 1);
    if (!ready || !os_atomic_cmpxchg(&controller_owner, 0, 1, acquire)) {
        return;
    }
    panicking = true;
    /* The latest retained bytes include the panic even when boot output has
     * accumulated faster than the host consumes it. No scheduling is needed. */
    if (!u.busy[3]) {
        uint64_t total = native_usb_log_total();
        if (total > u.cursor + 16384) {
            u.cursor = total - 16384;
        }
    }
    clock_interval_to_deadline(150, NSEC_PER_MSEC, &panic_deadline);
    while (mach_absolute_time() < panic_deadline && !u.failed && !u.reconnect) {
        poll_events();
        if (u.cursor >= native_usb_log_total() && !u.busy[3]) {
            break;
        }
        usb_delay(10);
    }
    panicking = false;
    os_atomic_store(&controller_owner, 0, release);
}

/* Deliberate restart from the self-reset timer.
 *
 * It runs late on purpose: the console ring is only parked to `misc` by the UFS path, which has
 * not run yet when this driver starts. Panicking or resetting earlier loses the whole log, so the
 * timer first flushes the ring and only then asks the platform to restart through the panic
 * restart type. That makes an unattended cycle end with both a reboot into Android and a log. */
static void usb_selfreset(thread_call_param_t p0 __unused, thread_call_param_t p1 __unused)
{
    printf("NativeUsbDebug: self-reset timer fired; flushing ring and restarting\n");
    if (native_ufs_console_ring_dump) {
        (void)native_ufs_console_ring_dump(0);
    }
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        (void)PEHaltRestart(T733_PE_PANIC_RESTART_CPU);
    }
    printf("NativeUsbDebug: restart request returned; parking\n");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void spi_probe_attach(void)
{
    if (spi_probe_status == 0 || !armcpu_spi_register || spi_probe_irq <= 0) {
        return;
    }
    IOReturn result = armcpu_spi_register((uint32_t)spi_probe_irq, false, spi_probe_handler, NULL);
    spi_probe_status = (result == kIOReturnSuccess) ? 0 : (int)result;
    IOReturn enabled = kIOReturnUnsupported;
    if (spi_probe_status == 0) {
        /* GINTMSK is 0xC144 (GINTSTS is 0xC140); the old 0xc14 wrote into reserved space, which is
         * why the mask always read back 0. Only the probe boot does this. */
        wr(0xc144, 0xffffffff);
        /* Registration alone programs group/priority/route but does not set GICD_ISENABLER. */
        if (armcpu_spi_enable) {
            enabled = armcpu_spi_enable((uint32_t)spi_probe_irq);
        }
    }
    printf("NativeUsbDebug: spi probe intid=%d status=%x enable=%x gintmsk=%08x gintsts=%08x gsts=%08x gic_ready=%u\n",
           spi_probe_irq, (unsigned)result, (unsigned)enabled, rd(0xc144), rd(0xc140), rd(0xc118),
           (unsigned)armcpu_gic_ready);
}

void native_usb_debug_start(void)
{
    static bool attempted;
    int enabled = 0;
    PE_parse_boot_argn("native-usb-debug", &enabled, sizeof(enabled));
    if (enabled != 1 || attempted) {
        return;
    }
    attempted = true;
    {
        int window_seconds = 8;
        PE_parse_boot_argn("native-usb-window", &window_seconds, sizeof(window_seconds));
        if (window_seconds < 2) {
            window_seconds = 2;
        }
        {
            if (window_seconds > 3600) {
                window_seconds = 3600;
            }
            clock_interval_to_deadline((uint32_t) window_seconds, NSEC_PER_SEC, &window_deadline);
            printf("NativeUsbDebug: polling window %d s\n", window_seconds);
        }
    }
    {
        PE_parse_boot_argn("native-usb-timer", &timer_arg, sizeof(timer_arg));
        PE_parse_boot_argn("native-usb-timer-ms", &timer_ms, sizeof(timer_ms));
        int selfreset = 0;
        PE_parse_boot_argn("native-usb-selfreset", &selfreset, sizeof(selfreset));
        if (selfreset > 0) {
            /* A timer-driven restart, independent of the polling thread: panic on purpose so the
             * panic path's PEHaltRestart(kPEPanicRestartCPUNoCallouts) reboots into Android. */
            uint64_t offset = 0, now = 0;
            nanoseconds_to_absolutetime((uint64_t)selfreset * NSEC_PER_SEC, &offset);
            absolutetime_to_nanoseconds(mach_absolute_time(), &now);
            thread_call_t call = thread_call_allocate(usb_selfreset, NULL);
            if (call != NULL) {
                thread_call_enter1_delayed(call, NULL, mach_absolute_time() + offset);
                printf("NativeUsbDebug: self-reset timer armed for %d s\n", selfreset);
            } else {
                printf("NativeUsbDebug: self-reset timer unavailable\n");
            }
        }
    }
    DTEntry chosen;
    const void *value = NULL;
    unsigned size = 0;
    if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
        SecureDTGetProperty(chosen, "native-usb-debug-config", &value, &size) != kSuccess ||
        size != sizeof(board)) {
        printf("NativeUsbDebug: missing board configuration\n");
        return;
    }
    memcpy(&board, value, sizeof(board));
    if (board.version != 1 || board.core_size < 0xe000 || board.core_size > 0x100000 ||
        board.gcc_size != 0x1000 || board.smmu_size > 0x100000 || board.smmu_size < 0x10000 ||
        board.stream > 0x7fff || board.stream == board.protected_stream) {
        printf("NativeUsbDebug: invalid board configuration\n");
        return;
    }
    vm_offset_t gcc = ml_io_map(board.gcc, board.gcc_size);
    vm_offset_t phy = ml_io_map(board.phy, 0x114);
    vm_offset_t eud = ml_io_map(board.eud, 4);
    if (!gcc || !phy || !eud) {
        return;
    }
    uint32_t power = read_reg(gcc, 4);
    const unsigned gates[] = {0x10, 0x1c, 0x18, 0x7c, 0x80};
    printf("NativeUsbDebug: GCC power=%08x PHY common=%08x EUD=%08x\n", power, read_reg(phy, 0x54),
           read_reg(eud, 0));
    if (!(power & (1U << 31))) {
        printf("NativeUsbDebug: firmware USB power unavailable\n");
        return;
    }
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i) {
        uint32_t gate = read_reg(gcc, gates[i]);
        printf("NativeUsbDebug: GCC +%x=%08x\n", gates[i], gate);
        if (gate & (1U << 31)) {
            printf("NativeUsbDebug: firmware USB clock halted\n");
            return;
        }
    }
    u.regs = ml_io_map(board.core, board.core_size);
    u.smmu = ml_io_map(board.smmu, board.smmu_size);
    vm_offset_t qs = ml_io_map(board.scratch, 0x100);
    if (!u.regs || !u.smmu || !qs) {
        return;
    }
    uint32_t id = rd(0xc120);
    unsigned width = rd(0xc140) >> 24;
    printf("NativeUsbDebug: id=%08x width=%u GCTL=%08x DCTL=%08x\n", id, width, rd(GCTL), rd(DCTL));
    if (((id >> 16) != 0x5533 && (id >> 16) != 0x3331) || ((rd(GCTL) >> 12) & 3) != 2) {
        return;
    }
    unsigned hardware = rd(0xc14c);
    unsigned inputs = (hardware >> 18) & 31;
    unsigned endpoints = (hardware >> 12) & 63;
    printf("NativeUsbDebug: hw in=%u total=%u\n", inputs, endpoints);
    if (inputs < 5 || endpoints < inputs + 4) {
        printf("NativeUsbDebug: insufficient composite endpoint resources in=%u total=%u\n",
               inputs, endpoints);
        return;
    }
    unsigned dma_bits = width < 44 ? width : 44;
    const unsigned smmu_widths[] = {32, 36, 40, 42, 44, 48};
    uint32_t id2 = read_reg(u.smmu, 0x28);
    for (unsigned shift = 0; shift <= 8; shift += 4) {
        unsigned encoding = (id2 >> shift) & 15;
        if (encoding >= sizeof(smmu_widths) / sizeof(smmu_widths[0])) {
            printf("NativeUsbDebug: smmu width encoding %u unsupported\n", encoding);
            return;
        }
        if (smmu_widths[encoding] < dma_bits) {
            dma_bits = smmu_widths[encoding];
        }
    }
    printf("NativeUsbDebug: dma_bits=%u\n", dma_bits);
    if (dma_bits < 32) {
        printf("NativeUsbDebug: dma_bits %u too narrow\n", dma_bits);
        return;
    }
    /* Static, DMA_SIZE-aligned buffer: contiguous and aligned by construction. kmem_alloc_contig()
     * never returned here, which blocked the main boot thread, so no allocator is used at all. */
    uintptr_t pool = (uintptr_t)dma_pool;
    uintptr_t aligned = (pool + (DMA_SIZE - 1)) & ~(uintptr_t)(DMA_SIZE - 1);
    u.dma = (vm_offset_t)aligned;
    ppnum_t pn = pmap_find_phys(kernel_pmap, (addr64_t)u.dma);
    u.pa = ptoa_64(pn);
    printf("NativeUsbDebug: dma=%llx pa=%llx pool=%llx\n",
           (unsigned long long)u.dma, (unsigned long long)u.pa, (unsigned long long)pool);
    if (!u.pa || (u.pa & (DMA_SIZE - 1)) || (u.dma & (DMA_SIZE - 1))) {
        printf("NativeUsbDebug: DMA area not %u-byte aligned (va=%llx pa=%llx)\n",
               (unsigned)DMA_SIZE, (unsigned long long)u.dma, (unsigned long long)u.pa);
        return;
    }
    if (!vusb_dma_allowed(u.pa, DMA_SIZE, width) || !stop_controller() || !configure_stream()) {
        printf("NativeUsbDebug: DMA/controller/stream handoff failed\n");
        return;
    }
    write_reg(qs, 0x10, read_reg(qs, 0x10) | (1U << 20) | (1U << 28));
    write_reg(qs, 0x30, read_reg(qs, 0x30) | (1U << 24));
    u.coding[1] = 0xc2;
    u.coding[2] = 1;
    u.coding[6] = 8;
    if (!start_controller()) {
        printf("NativeUsbDebug: start_controller failed failed=%d last=%s DCTL=%08x DSTS=%08x\n",
               (int)u.failed, u.last_failure ? u.last_failure : "-", rd(DCTL), rd(DSTS));
        return;
    }
    ready = true;
    printf("NativeUsbDebug: start done DCTL=%08x DSTS=%08x EVTCNT=%08x failed=%d\n",
           rd(DCTL), rd(DSTS), rd(GEVNTCOUNT) & 0xffff, (int)u.failed);
    {
        /* Deliberate panic so the halt/restart path can be exercised on demand: with the panic
         * restart hook now issuing PSCI SYSTEM_RESET, this must bring the phone back to Android
         * without anyone touching it. Boot arg native-usb-panic=1. */
        int mustpanic = 0;
        PE_parse_boot_argn("native-usb-panic", &mustpanic, sizeof(mustpanic));
        if (mustpanic == 1) {
            printf("NativeUsbDebug: deliberate panic for the restart test\n");
            panic("NativeUsbDebug: restart test");
        }
    }
    thread_t thread;
    /* Tried BASEPRI_BACKGROUND (46) on 2026-11-10 19:53: the boot then panicked in early mount
     * with an instruction fetch abort at pc 0 taken from sleh_irq, so the low priority is backed
     * out until the starvation fix can be done without perturbing early-boot timing. */
    if (kernel_thread_start(usb_thread, NULL, &thread) != KERN_SUCCESS) {
        printf("NativeUsbDebug: kernel_thread_start failed\n");
        ready = false;
        (void)stop_controller();
        return;
    }
    thread_deallocate(thread);
    /* Timer-driven servicing: this is the path that actually keeps answering the host. */
    poll_calls[0] = thread_call_allocate(usb_poll_call, (thread_call_param_t)(uintptr_t)0);
    poll_calls[1] = thread_call_allocate(usb_poll_call, (thread_call_param_t)(uintptr_t)1);
    if ((USE_POLL_TIMER || timer_arg) && poll_calls[0] != NULL && poll_calls[1] != NULL) {
        printf("NativeUsbDebug: poll timer armed\n");
        usb_poll_rearm(1);
    } else {
        printf("NativeUsbDebug: poll timer unavailable\n");
        poll_calls[0] = poll_calls[1] = NULL;
    }
    printf("NativeUsbDebug: running T733DBG001 DMA=%llx; waiting for host DTR\n", u.pa);
}
#endif
