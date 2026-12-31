#!/usr/bin/env python3
import sys
P = "/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/kern/sched_prim.c"
src = open(P).read()
OLD = """		if (on_queue) {
			return;
		}
		thread->__runq.runq = PROCESSOR_NULL;
	}
	thread_assert_runq_null(thread);
"""
NEW = """		(void)on_queue;
		/* UNIXNU 2026-11-13 TEST: runq_links.next is not an enqueue test (clutch-bucket
		 * members keep it NULL), so clearing __runq.runq and falling through can insert an
		 * already-queued thread a second time and corrupt clutch bucket accounting.
		 * For this build: keep the ownership, do not enqueue again, just log. */
		kprintf("NativeRunqHealOff tid=%d old=%p onq=%d\n", thread_tid(thread),
		    (void *)old_runq, (int)on_queue);
		return;
	}
	thread_assert_runq_null(thread);
"""
if NEW.split("\n")[1] in src:
    print("ok (already patched)")
    sys.exit(0)
if OLD not in src:
    print("PEND (pattern not found)")
    sys.exit(2)
open(P, "w").write(src.replace(OLD, NEW, 1))
print("patched")
