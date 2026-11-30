/* Trace output, buffered periodic reports, end-of-run report and guest traps.
 * Split out of the old hostrt.c; see docs/hostrt-modules.md. */
#include <stdio.h>
#include <stdlib.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"
#include "hostrt_internal.h"

static FILE *g_trace;

void trace_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_trace) { vfprintf(g_trace, fmt, ap); fflush(g_trace); }
    va_end(ap);
}

/* [Recomps#1] reports in one write (long frames at 120 fps, 2026-10-21): stdout is unbuffered (boot.c: nothing is lost at
 * a crash), so every printf is a write of its own, ~50 us each on the owner's PC; the report every 300 frames was 35-70 of
 * them, 5-8 ms of the render thread's present job, and the next frame came late (over 10 ms at 120 fps in nearly every
 * stretch of 300 frames). Between rpt_begin() and rpt_end() the printf calls of code that maps printf to rpt_printf (the
 * periodic reports) go into a buffer of this thread, written in one call at the outermost rpt_end(); outside, rpt_printf
 * prints at once, as printf. A crash inside a report loses that report's lines. */
#define RPT_CAP 32768
static _Thread_local char *t_rpt;
static _Thread_local int t_rpt_len, t_rpt_depth;
static void rpt_write(void) { if (t_rpt_len) { fwrite(t_rpt, 1, (size_t)t_rpt_len, stdout); t_rpt_len = 0; } }
void rpt_begin(void) { t_rpt_depth++; }
void rpt_end(void) { if (t_rpt_depth > 0 && --t_rpt_depth == 0) { rpt_write(); fflush(stdout); } }
int rpt_printf(const char *fmt, ...) {
    va_list ap;
    int n;
    if (t_rpt_depth > 0 && !t_rpt) t_rpt = malloc(RPT_CAP);
    if (t_rpt_depth <= 0 || !t_rpt) { va_start(ap, fmt); n = vprintf(fmt, ap); va_end(ap); return n; }
    va_start(ap, fmt); n = vsnprintf(t_rpt + t_rpt_len, (size_t)(RPT_CAP - t_rpt_len), fmt, ap); va_end(ap);
    if (n >= 0 && n < RPT_CAP - t_rpt_len) { t_rpt_len += n; return n; }
    rpt_write();                                   /* full: what is there goes out first, then this line again */
    va_start(ap, fmt); n = vsnprintf(t_rpt, RPT_CAP, fmt, ap); va_end(ap);
    if (n >= 0 && n < RPT_CAP) { t_rpt_len = n; return n; }
    t_rpt_len = 0;
    va_start(ap, fmt); n = vprintf(fmt, ap); va_end(ap);      /* longer than the buffer: at once, as before */
    return n;
}

/* Register context of the guest code running on this host thread, for crash reports. */
_Thread_local Ctx *t_cur_ctx;
Ctx *current_guest_ctx(void) { return t_cur_ctx; }            /* [Recomps#1] watch.c */

void dump_guest_registers(void) {
    Ctx *c = t_cur_ctx;
    if (!c) return;
    printf("last guest function entered: f_%llx\n", (unsigned long long)c->fn);
    printf("guest registers:\n");
    for (int i = 0; i < 31; i++)
        printf("  x%-2d %016llx%s", i, (unsigned long long)c->x[i], i % 3 == 2 ? "\n" : "");
    printf("  sp  %016llx\n", (unsigned long long)c->x[31]);
}

void hostrt_report_init(const char *trace_path) {
    g_trace = fopen(trace_path, "w");
}

void report_and_exit(int code) {
    audit_exit_counts();
    print_import_summary(stdout);
    print_hostfn_summary(stdout);
    print_devinfo_summary(stdout);
    display_report(stdout);
    audio_report(stdout);
    hid_report(stdout);
    os_thread_report(stdout);
    if (g_trace) { print_import_summary(g_trace); print_hostfn_summary(g_trace); fclose(g_trace); }
    fflush(stdout);
    ExitProcess((UINT)code);
}

void guest_trap(const char *what, uint64_t addr) {
    printf("\nGUEST TRAP: %s (0x%llx)\n", what, (unsigned long long)addr);
    trace_printf("GUEST TRAP: %s (0x%llx)\n", what, (unsigned long long)addr);
    RaiseException(0xE0000001, 0, 0, NULL);
    report_and_exit(2);
}
void guest_unimpl(uint64_t pc, uint32_t insn, const char *what) {
    printf("\nUNTRANSLATED INSTRUCTION at 0x%llx: %08x (%s)\n", (unsigned long long)pc, insn, what);
    trace_printf("UNTRANSLATED INSTRUCTION at 0x%llx: %08x (%s)\n", (unsigned long long)pc, insn, what);
    RaiseException(0xE0000002, 0, 0, NULL);
    report_and_exit(3);
}
void guest_svc(Ctx *c, uint32_t number) { (void)c; guest_trap("svc (direct kernel call)", number); }
