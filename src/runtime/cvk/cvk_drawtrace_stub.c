/* CerezaPC cvk — draw trace: stubs for the Windows/PE target (Fase 8.5).
 *
 * cvk_drawtrace.c is a Linux reverse-engineering aid built on perf_event_open,
 * <linux/hw_breakpoint.h>, dladdr and a ucontext signal handler; none of it
 * exists on the PE side. build_game.py skips that file for --windows and
 * compiles this one instead, so cvk_rec.c / cvk_entry.c keep their call sites
 * without a single #ifdef in cvk's hot path.
 *
 * On the Linux target this file compiles to an empty translation unit (the
 * body is behind _WIN32), so the real implementation is never duplicated.
 *
 * Budget: <= 120 lines.
 */
#ifdef _WIN32

#include <stdio.h>

#include "cvk_draw.h"

/* CVK_DRAW_TRACE=1 is a Linux-only diagnosis: no-op in the PE, and the
 * reporter has nothing to print. */
int cvk_drawtrace_on(void) {
    return 0;
}

void cvk_drawtrace(const Ctx *c, uint32_t count, uint32_t instances,
                   uint64_t index_addr, uint32_t first) {
    (void)c;
    (void)count;
    (void)instances;
    (void)index_addr;
    (void)first;
}

void cvk_drawtrace_report(FILE *out) {
    (void)out;
}

#endif /* _WIN32 */
