/* Host runtime entry point (orchestrator / thin shell).
 *
 * This used to be one 900-line file holding the image loader, the guest->host
 * dispatch tables, import dispatch, crash reporting and the fake audit at once.
 * It is now split into independent hostrt_*.c modules; this file only wires
 * their life cycle, in the very same order the old runtime_init() used.
 * See docs/hostrt-modules.md for the map of modules and shared state. */
#include "hostrt.h"
#include "hostrt_internal.h"

void runtime_init(const char *elf, const char *trace_path) {
    hostrt_import_init();           /* handler / call-count / order tables, WT_IMPORT_COUNTS */
    hostrt_dispatch_init();        /* by-host table, guest->host hash, sanity report */
    hostrt_report_init(trace_path);/* open the trace file */
    hostrt_crash_install();        /* signal / exception reporter */
    hostrt_image_load(elf);        /* map main.elf, apply relocations, protect R-X/R-- */
    hostrt_prefetch_start();       /* page the lifted code in on a worker thread */
}
