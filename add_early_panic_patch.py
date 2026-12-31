#!/usr/bin/env python3
"""Add the early-panic message patch to the device patch series.

With no current thread the ordinary panic path faults inside current_thread() before it prints anything, so
this reports the panic message on the early console instead and stops.
"""
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
PATCH = REPO / 'patches/t733-xnu/zzzzzzzz-early-panic-text.patch'
SERIES = REPO / 'patches/t733-xnu/series'

TAB = '\t'
PATCH_TEXT = f"""--- a/osfmk/arm64/sleh.c
+++ b/osfmk/arm64/sleh.c
@@ -501,6 +501,18 @@
 {TAB}ss_valid = is_saved_state64(ss);
 {TAB}arm_saved_state64_t *state = saved_state64(ss);
 
 {TAB}if (ss_valid) {{
 {TAB}{TAB}arm_early_stage(35, 0x00800000, "Synchronous exception saved state");
 {TAB}{TAB}arm_early_value("PC", state->pc);
 {TAB}{TAB}arm_early_value("LR", state->lr);
 {TAB}{TAB}arm_early_value("ESR", state->esr);
 {TAB}{TAB}arm_early_value("FAR", state->far);
 {TAB}}}
+{TAB}/*
+{TAB} * UNIXNU_EARLY_PANIC_TEXT: before any thread exists (TPIDR_EL1 == 0) the ordinary panic path
+{TAB} * faults inside current_thread() and the message is never printed, so put it on the early
+{TAB} * console and stop instead of looping through the fault.
+{TAB} */
+{TAB}if (current_thread_fast() == NULL) {{
+{TAB}{TAB}arm_early_stage(36, 0x00c00000, msg);
+{TAB}{TAB}for (;;) {{
+{TAB}{TAB}{TAB}__asm__ volatile ("wfe");
+{TAB}{TAB}}}
+{TAB}}}
 {TAB}os_atomic_cmpxchg(&original_faulting_state, NULL, state, seq_cst);
 
 {TAB}// rdar://80659177
"""

PATCH.write_text(PATCH_TEXT)

series = io.open(SERIES, encoding='utf-8').read()
entry = 'device:patches/t733-xnu/zzzzzzzz-early-panic-text.patch'
if entry in series:
    print('series already lists the patch')
else:
    SERIES.write_text(series.rstrip('\n') + '\n' + entry + '\n')
    print('series: early-panic patch appended')
print(PATCH)
