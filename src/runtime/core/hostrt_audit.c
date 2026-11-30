/* ---------------------------------------------------------------- fake audit (plan\FAKE_AUDIT.md)
 * A handler is "trivial" when its machine code does nothing but store constants into the guest context and
 * return: the generic ret0 / nothing / ret1 handlers, and every handler with a name of its own whose body is
 * the same thing. The test looks at the compiled code, so it does not depend on what a handler is called or
 * on which source file it lives in.
 *   WT_STRICT=1        any import or run-time host function (vtable slot, NVN entry) bound to a trivial
 *                        handler that the audit does not white-list as CORRECT-BY-SEMANTICS, and any function
 *                        import without a handler, stops the program with a list (exit code 5).
 *   WT_STRICT=report   same list, without stopping.
 *   WT_STRICT=path     the check of the PATH that is played: nothing stops at start-up; the program stops (exit code 5)
 *                        at the first CALL of an import or run-time host function whose audit row is open (FAKE, WRONG or
 *                        unclassified in plan\fake_audit.csv -- every open row, not only the do-nothing bodies; list
 *                        generated into fake_openlist.h by tools_audit\fake_census.py). WT_STRICT=pathreport lists the
 *                        calls without stopping. A run to the battle that ends by its time limit under WT_STRICT=path
 *                        called no fake function.
 *   WT_AUDIT_DUMP=<f>  write every import and its binding (handler RVA, trivial kind) to <f> after the
 *                        registrations and exit: input of tools_audit\fake_census.py.
 *   WT_AUDIT_COUNTS=<f> at exit, write the call count of every import and run-time host function. */
/* Split out of the old hostrt.c; see docs/hostrt-modules.md. */
#include <stdio.h>
#include <stdlib.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"
#include "hostrt_internal.h"
#include "fake_whitelist.h"
#include "fake_openlist.h"

unsigned char *g_import_open;        /* per import: 1 = an OPEN row of the fake audit (WT_STRICT=path) */

/* 0 = real code; 1 = empty body; 2 = only stores constants (x0 := *x0 when *sets_x0) */
int audit_trivial(ImportFn fn, long long *x0, int *sets_x0) {
    const unsigned char *p = (const unsigned char *)fn;
    int stores = 0;
    long long rax = 0;
    *x0 = 0; *sets_x0 = 0;
    if (!p) return 0;
    for (int hop = 0; hop < 4 && p[0] == 0xE9; hop++) p = p + 5 + *(const int *)(p + 1);      /* linker thunk / tail jump */
    for (int step = 0; step < 12; step++) {
        const unsigned char *q = p;
        int w = 0;
        if (q[0] == 0xC3) return stores ? 2 : 1;
        if (q[0] == 0x48) { w = 1; q++; }
        if (q[0] == 0xC7 && (q[1] == 0x01 || q[1] == 0x41 || q[1] == 0x81)) {                   /* mov [rcx+d], imm32 */
            long long disp = 0;
            int modrm = q[1];
            q += 2;
            if (modrm == 0x41) { disp = (signed char)q[0]; q += 1; } else if (modrm == 0x81) { disp = *(const int *)q; q += 4; }
            if (disp == 0) { *x0 = w ? (long long)*(const int *)q : (long long)*(const unsigned *)q; *sets_x0 = 1; }
            q += 4; stores++; p = q; continue;
        }
        if (w && q[0] == 0x83 && q[1] == 0x21 && q[2] == 0x00) { *x0 = 0; *sets_x0 = 1; stores++; p = q + 3; continue; }   /* and qword [rcx], 0 */
        if (w && q[0] == 0xB8) { rax = *(const long long *)(q + 1); p = q + 9; continue; }      /* movabs rax, imm64 */
        if (!w && q[0] == 0xB8) { rax = *(const unsigned *)(q + 1); p = q + 5; continue; }      /* mov eax, imm32 */
        if (!w && q[0] == 0x31 && q[1] == 0xC0) { rax = 0; p = q + 2; continue; }               /* xor eax, eax */
        if (w && q[0] == 0x89 && q[1] == 0x01) { *x0 = rax; *sets_x0 = 1; stores++; p = q + 2; continue; }   /* mov [rcx], rax */
        if (!w && q[0] == 0x0F && q[1] == 0x57 && q[2] == 0xC0) { p = q + 3; continue; }        /* xorps xmm0, xmm0 */
        if (!w && q[0] == 0x0F && (q[1] == 0x11 || q[1] == 0x29) && (q[2] == 0x41 || q[2] == 0x81)) {   /* movups/movaps [rcx+d], xmm0 */
            p = q + (q[2] == 0x41 ? 4 : 7); stores++; continue;
        }
        return 0;
    }
    return 0;
}

static int audit_listed(const char *name) {
    int lo = 0, hi = (int)(sizeof audit_whitelist / sizeof audit_whitelist[0]) - 1;
    while (lo <= hi) {                                       /* the generated list is sorted with strcmp */
        int mid = (lo + hi) / 2, r = strcmp(audit_whitelist[mid], name);
        if (r == 0) return 1;
        if (r < 0) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

static int g_strict = -1;                  /* 0 off, 1 stop, 2 report, 3 path (stop at the first call of an open row), 4 pathreport */
static int g_audit_started, g_audit_hostfn_bad;   /* before audit_startup, host-function findings are only counted, so the whole list is printed */
static int audit_mode(void) {
    if (g_strict < 0) {
        const char *e = getenv("WT_STRICT");
        g_strict = !e || !e[0] || !strcmp(e, "0") ? 0 : !strcmp(e, "report") ? 2 : !strcmp(e, "path") ? 3 : !strcmp(e, "pathreport") ? 4 : 1;
    }
    return g_strict;
}

int audit_strict_on(void) { return audit_mode() == 1 || audit_mode() == 3; }
static int audit_open(const char *name) {
    int lo = 0, hi = (int)(sizeof audit_openlist / sizeof audit_openlist[0]) - 1;
    while (lo <= hi) {                                       /* the generated list is sorted with strcmp */
        int mid = (lo + hi) / 2, r = strcmp(audit_openlist[mid], name);
        if (r == 0) return 1;
        if (r < 0) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}
int audit_path_hostfn(const char *name) { return audit_mode() >= 3 && audit_open(name); }
static volatile LONG g_audit_path_hits;
void audit_path_hit(const char *list, const char *name, uint64_t from) {
    InterlockedIncrement(&g_audit_path_hits);
    printf("STRICT(path): %s \"%s\" was called (from 0x%llx) and its audit row is open (plan\\fake_audit.csv)\n", list, name, (unsigned long long)from);
    trace_printf("STRICT(path): %s \"%s\" called, audit row open\n", list, name);
    if (g_strict == 3) { printf("STRICT(path): stopping (WT_STRICT=pathreport lists the calls without stopping)\n"); fflush(stdout); report_and_exit(5); }
}
static void audit_describe(char *buf, size_t size, int kind, long long x0, int sets) {
    if (kind == 1) snprintf(buf, size, "empty body");
    else if (sets) snprintf(buf, size, "only returns the constant 0x%llx", (unsigned long long)x0);
    else snprintf(buf, size, "only stores constants");
}

/* A run-time host function (vtable slot, NVN entry point) was handed out: check it. */
void audit_hostfn(const char *name, ImportFn fn) {
    long long x0; int sets, kind;
    char what[96];
    if (!audit_mode() || audit_mode() >= 3 || !fn) return;
    kind = audit_trivial(fn, &x0, &sets);
    if (!kind || audit_listed(name)) return;
    audit_describe(what, sizeof what, kind, x0, sets);
    printf("STRICT: run-time host function \"%s\" is bound to a do-nothing handler (%s) that the audit does not white-list\n", name, what);
    trace_printf("STRICT: run-time host function \"%s\": %s\n", name, what);
    g_audit_hostfn_bad++;
    if (g_strict == 1 && g_audit_started) { printf("STRICT: stopping (WT_STRICT=report lists everything without stopping)\n"); fflush(stdout); ExitProcess(5); }
}

static void audit_write(const char *path, int with_counts) {
    FILE *f = fopen(path, "w");
    uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    if (!f) { printf("audit: cannot write %s\n", path); return; }
    fprintf(f, "# list\tname\tcalls\thandler_rva\tkind\tx0\tdata_redirect\n");
    for (int i = 0; i < dyn_sym_count; i++) {
        long long x0 = 0; int sets = 0, kind;
        if (dyn_syms[i].defined || !dyn_syms[i].name[0]) continue;
        kind = g_handlers[i] ? audit_trivial(g_handlers[i], &x0, &sets) : -1;
        fprintf(f, "import\t%s\t%llu\t%llx\t%d\t%s%llx\t%d\n", dyn_syms[i].name, with_counts ? g_import_calls[i] : 0ull,
                g_handlers[i] ? (unsigned long long)((uintptr_t)g_handlers[i] - base) : 0ull, kind, sets ? "" : "-", (unsigned long long)x0,
                (int)(g_import_addr && g_import_addr[i]));
    }
    for (int i = 0; i < g_hostfn_count; i++) {
        long long x0 = 0; int sets = 0;
        int kind = g_hostfn[i].fn ? audit_trivial(g_hostfn[i].fn, &x0, &sets) : -1;
        fprintf(f, "hostfn\t%s\t%lld\t%llx\t%d\t%s%llx\t0\n", g_hostfn[i].name, with_counts ? (long long)g_hostfn[i].calls : 0ll,
                g_hostfn[i].fn ? (unsigned long long)((uintptr_t)g_hostfn[i].fn - base) : 0ull, kind, sets ? "" : "-", (unsigned long long)x0);
    }
    fclose(f);
}

void audit_exit_counts(void) {
    const char *p = getenv("WT_AUDIT_COUNTS");
    if (p && p[0]) audit_write(p, 1);
}

/* Called by boot.c after the last registration. */
void audit_startup(void) {
    const char *dump = getenv("WT_AUDIT_DUMP");
    int bad = 0, trivial = 0, listed = 0, unbound = 0;
    for (int i = 0; i < dyn_sym_count; i++) {
        long long x0; int sets, kind;
        char what[96];
        const char *name = dyn_syms[i].name;
        if (dyn_syms[i].defined || !name[0]) continue;
        if (!g_handlers[i]) {
            if (g_import_addr && g_import_addr[i]) continue;         /* data symbol with its real value (sdkdata.c, C++ runtime tables) */
            unbound++;
            if (audit_listed(name)) { listed++; continue; }
            bad++;
            if (audit_mode() == 1 || audit_mode() == 2) printf("STRICT: import \"%s\" has no handler and no data (a call would return 0)\n", name);
            continue;
        }
        kind = audit_trivial(g_handlers[i], &x0, &sets);
        if (!kind) continue;
        trivial++;
        if (audit_listed(name)) { listed++; continue; }
        bad++;
        if (audit_mode() == 1 || audit_mode() == 2) { audit_describe(what, sizeof what, kind, x0, sets); printf("STRICT: import \"%s\" is bound to a do-nothing handler (%s)\n", name, what); }
    }
    printf("fake audit: %d imports bound to do-nothing handlers, %d without handler or data; %d white-listed as correct by semantics, %d NOT white-listed%s\n",
           trivial, unbound, listed, bad, audit_mode() ? "" : " (WT_STRICT=1 lists them and stops)");
    if (dump && dump[0]) { audit_write(dump, 0); fflush(stdout); ExitProcess(0); }
    if (audit_mode() >= 3) {
        int open_n = 0;
        g_import_open = calloc((size_t)dyn_sym_count, 1);
        for (int i = 0; i < dyn_sym_count; i++)
            if (!dyn_syms[i].defined && dyn_syms[i].name[0] && audit_open(dyn_syms[i].name)) { g_import_open[i] = 1; open_n++; }
        printf("STRICT(path): %d imports have an open audit row; the run %s at the first one that is called\n", open_n, g_strict == 3 ? "stops" : "reports");
    }
    g_audit_started = 1;
    bad += g_audit_hostfn_bad;
    if (bad && audit_mode() == 1) {
        printf("STRICT: %d binding(s) are neither real nor proven correct: stopping. See plan\\FAKE_AUDIT.md; regenerate the list with python tools_audit\\fake_census.py\n", bad);
        fflush(stdout);
        ExitProcess(5);
    }
}
