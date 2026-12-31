// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <kern/startup.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>

extern void native_adreno_a6xx_start(void);

/* Do not publish the GPU control service while the prelinked kexts are still being
 * registered. Called straight from the EARLY_BOOT rank, native_adreno_a6xx_start()
 * publishes an IOService exactly while the kext registrar walks AppleARMPlatform and
 * ApplePMGR: one run then stalled inside ApplePMGR's class registration (582 console
 * lines in 660 s, output corrupted to "Kext coad."), and the run that got past it
 * reached launchd with AMFI rejecting the adhoc signature ("unsuitable CT policy 0"),
 * which our watchdog policy turns into a panic. A kernel thread that sleeps first keeps
 * the IOKit registry untouched until the boot has settled, then starts the driver with
 * the same entry point.
 *
 * A boot argument cannot carry the delay: the kernel command line is already 1014 of
 * its 1016 bytes (unixnu: the kernel command line is 1044 bytes; the limit is 1016). */
#define GPU_START_DELAY_SECONDS 30

static int gpu_start_delay_event;

static void delayed_gpu_start(void *argument, wait_result_t result)
{
    (void)argument;
    (void)result;
    uint64_t deadline = 0;

    thread_set_thread_name(current_thread(), "adreno-delayed-start");
    clock_interval_to_deadline(GPU_START_DELAY_SECONDS, NSEC_PER_SEC, &deadline);
    assert_wait_deadline((event_t)&gpu_start_delay_event, THREAD_UNINT, deadline);
    (void)thread_block(THREAD_CONTINUE_NULL);
    kprintf("AdrenoLateStart: %u s after startup, handing over to native_adreno_a6xx_start\n",
        GPU_START_DELAY_SECONDS);
    native_adreno_a6xx_start();
}

static void start_gpu(const void *argument)
{
    thread_t thread = NULL;

    (void)argument;
    if (kernel_thread_start(delayed_gpu_start, NULL, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    }
}

STARTUP_ARG(EARLY_BOOT, STARTUP_RANK_LAST, start_gpu, 0);
