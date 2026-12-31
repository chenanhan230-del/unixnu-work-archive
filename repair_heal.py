#!/usr/bin/env python3
P = "/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/kern/sched_prim.c"
src = open(P).read()
bad = 'kprintf("NativeRunqHealOff tid=%d old=%p onq=%d\n", thread_tid(thread),'
good = 'kprintf("NativeRunqHealOff tid=%d old=%p onq=%d' + chr(92) + 'n", thread_tid(thread),'
if bad in src:
    src = src.replace(bad, good, 1)
    open(P, "w").write(src)
    print("repaired")
elif good in src:
    print("already ok")
else:
    print("pattern missing")
