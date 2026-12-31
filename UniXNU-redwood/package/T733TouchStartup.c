// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <kern/startup.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>

extern void t733_touch_start(void);

/* Wait for IOBSD/display readiness; the 300 s timer is only a fallback.
 * Do not start the touch worker inside the EARLY_BOOT rank.  With t733-touch=1 the worker
 * reaches the TLMM, the touch clocks and the Geni SPI controller while the prelinked kexts are
 * still being registered; the boot then dies before the USB console is enumerated (an empty
 * capture) and the tablet reboots.  A kernel thread that sleeps first keeps the hardware quiet
 * until the boot has settled and launches the same worker afterwards; the boot argument still
 * decides whether touch is wanted at all. */
#define TOUCH_START_DELAY_SECONDS 300

static int touch_start_event;
static unsigned touch_boot_ready;

/* Signalled after IOBSD and display class registration complete. */
void t733_touch_boot_ready(void)
{
    __atomic_store_n(&touch_boot_ready, 1u, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&touch_start_event);
}

static void delayed_touch_start(void *argument, wait_result_t result)
{
    uint64_t deadline = 0;

    (void)argument;
    (void)result;
    kprintf("T733 touch: delayed_touch_start: entered\n");
    thread_set_thread_name(current_thread(), "t733-touch-delayed");
    clock_interval_to_deadline(TOUCH_START_DELAY_SECONDS, NSEC_PER_SEC, &deadline);
    while (!__atomic_load_n(&touch_boot_ready, __ATOMIC_ACQUIRE)) {
        assert_wait_deadline((event_t)&touch_start_event, THREAD_UNINT, deadline);
        if (__atomic_load_n(&touch_boot_ready, __ATOMIC_ACQUIRE)) {
            clear_wait(current_thread(), THREAD_AWAKENED);
        }
        if (thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT) break;
    }
    kprintf("T733 touch: startup gate ready=%u fallback=%us\n",
        __atomic_load_n(&touch_boot_ready, __ATOMIC_ACQUIRE), TOUCH_START_DELAY_SECONDS);
    t733_touch_start();
}

static void
start_touch(const void *argument)
{
    thread_t thread = THREAD_NULL;

    (void)argument;
    if (kernel_thread_start(delayed_touch_start, NULL, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    }
}

STARTUP_ARG(EARLY_BOOT, STARTUP_RANK_LAST, start_touch, 0);
