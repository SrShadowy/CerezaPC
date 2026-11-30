/* Internal contract between the host runtime modules (hostrt_*.c).
 *
 * Only POD declarations, extern shared state and free-function prototypes:
 * no logic, no guest-memory access, no guest offsets leak here. The public
 * interface stays in hostrt.h; a module never includes another module's .c.
 * See docs/hostrt-modules.md for the split and the ownership of each symbol. */
#ifndef CEREZA_HOSTRT_INTERNAL_H
#define CEREZA_HOSTRT_INTERNAL_H

#include <stdio.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"

/* ---------------------------------------------------------------- shared state
 * Defined in the domain .c that owns each of them; domain-private state stays
 * static in its own .c. Declared here so no module has to include a sibling. */
#define MAX_HOSTFN 4096
typedef struct {
    char name[72];
    ImportFn fn;
    volatile LONG64 calls;
    LONG64 first;
} HostFn;

extern ImportFn *g_handlers;                 /* hostrt_import.c: one handler per dynamic symbol */
extern unsigned long long *g_import_calls;   /* hostrt_import.c: per-import call counts */
extern uint64_t *g_import_addr;              /* hostrt_import.c: per-symbol address override (0 = placeholder) */
extern volatile LONG g_guest_frozen;          /* hostrt_import.c: pcmenu.c suspends guest threads here */
extern unsigned char *g_import_open;         /* hostrt_audit.c: WT_STRICT=path open rows, per import */
extern FnEntry *g_by_host;                  /* hostrt_dispatch.c: fn_table sorted by host code address */
extern HostFn g_hostfn[MAX_HOSTFN];          /* hostrt_dispatch.c: run-time host function slots */
extern volatile LONG g_hostfn_count;         /* hostrt_dispatch.c */
extern _Thread_local Ctx *t_cur_ctx;         /* hostrt_report.c: guest context of this host thread */

/* ---------------------------------------------------------------- life cycle
 * Called, in this order, by runtime_init() in hostrt.c. */
void hostrt_import_init(void);
void hostrt_dispatch_init(void);
void hostrt_report_init(const char *trace_path);
void hostrt_crash_install(void);
void hostrt_image_load(const char *elf);
void hostrt_prefetch_start(void);

/* ---------------------------------------------------------------- hostrt_report.c */
void dump_guest_registers(void);
/* current_guest_ctx / trace_printf / rpt_* / report_and_exit / guest_trap are in hostrt.h */

/* ---------------------------------------------------------------- hostrt_import.c */
uint64_t import_address(int sym);            /* also used by nncxxrt.c */
void guest_freeze_wait(void);                /* kept global for ABI parity with the old hostrt.c */
/* register_imports / import_* / print_import_summary are in hostrt.h */

/* ---------------------------------------------------------------- hostrt_audit.c */
void audit_startup(void);                    /* boot.c, after the last registration */
void audit_exit_counts(void);                /* report_and_exit */
void audit_hostfn(const char *name, ImportFn fn);
int audit_path_hostfn(const char *name);
void audit_path_hit(const char *list, const char *name, uint64_t from);
int audit_strict_on(void);

/* ---------------------------------------------------------------- reports supplied by other subsystems */
void print_devinfo_summary(FILE *out);       /* nvn_stub.c */
void display_report(FILE *out);              /* display_telemetry.c */
void audio_report(FILE *out);                /* nnaudio.c */
void hid_report(FILE *out);                 /* nnhid_xinput.c */
void os_thread_report(FILE *out);           /* os_threads.c */
const char *guest_thread_name_of(DWORD tid);/* os_threads.c (crash reporter) */
long long nvn_front_frame_next(void);       /* nvn_front.c (WT_IMPORT_WATCH) */

/* ---------------------------------------------------------------- diagnostics declared ad-hoc elsewhere */
uint64_t icall_first_x0(uint64_t target);     /* hostrt_dispatch.c; boot_diag.c */
void icall_dump(FILE *out, uint64_t main_ctx);/* hostrt_dispatch.c; boot_diag.c */

#endif /* CEREZA_HOSTRT_INTERNAL_H */
