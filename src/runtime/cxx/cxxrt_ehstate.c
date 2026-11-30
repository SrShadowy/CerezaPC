/* Per-Ctx exception state (fiber-local storage, with the old table as a fallback).
 * Split out of the old nncxxrt.c; see docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

/* 2026-10-13, the owner's freeze (ssbu_native_freeze.txt: main thread spinning in eh_state under eh_throw for 20 s at
 * game frame 33777). The state used to live in a table of 4,096 entries keyed by the ADDRESS of the Ctx, entries never
 * removed: every Ctx that ever threw at a new address (contexts on the stack, contexts of threads that came and went)
 * took an entry for ever, and with the table full the insert loop below never found a free slot and never ended.
 * The C++ ABI keeps this state per THREAD (__cxa_get_globals); a guest fiber is a Windows fiber here (os_threads.c), so
 * fiber-local storage is exactly "one state per guest thread and per guest fiber", needs no table, cannot fill up, and is
 * freed by the system when the thread or fiber ends. A context on the stack now shares the state of the fiber it runs
 * on, which is what a throw that crosses it needs. WT_EH_STATE=table restores the old table (bounded: it stops with a
 * report instead of spinning). */
#define EH_STATES 4096
static EhState g_eh_state[EH_STATES];
static SRWLOCK g_eh_state_lock = SRWLOCK_INIT;
static DWORD g_eh_fls = FLS_OUT_OF_INDEXES;
static volatile LONG g_eh_mode;                     /* 0 not decided, 1 fiber-local, 2 the old table */
static void WINAPI eh_fls_free(void *p) {            /* a thread or fiber ended: its list and states go with it */
    struct { int n, cap, clock; EhState **e; int *used; } *f = p;
    if (!f) return;
    for (int i = 0; i < f->n; i++) free(f->e[i]);
    free(f->e); free(f->used); free(f);
}
static EhState *eh_state_table(Ctx *c) {
    unsigned h = (unsigned)((P64(c) >> 6) * 2654435761u) % EH_STATES;
    for (int probe = 0; probe < EH_STATES; probe++, h = (h + 1) % EH_STATES) {
        Ctx *seen = g_eh_state[h].c;
        if (seen == c) return &g_eh_state[h];
        if (!seen) break;
    }
    AcquireSRWLockExclusive(&g_eh_state_lock);
    int probe = 0;
    for (; probe < EH_STATES; probe++, h = (h + 1) % EH_STATES) {
        if (g_eh_state[h].c == c) break;
        if (!g_eh_state[h].c) { g_eh_state[h].c = c; break; }
    }
    ReleaseSRWLockExclusive(&g_eh_state_lock);
    if (probe == EH_STATES) { printf("\nC++ RUNTIME: the exception-state table is full (%d contexts)\n", EH_STATES); report_and_exit(3); }
    return &g_eh_state[h];
}
EhState *eh_state(Ctx *c) {
    if (!g_eh_mode) {
        AcquireSRWLockExclusive(&g_eh_state_lock);
        if (!g_eh_mode) {
            const char *e = getenv("WT_EH_STATE");
            if (e && !strcmp(e, "table")) g_eh_mode = 2;
            else { g_eh_fls = FlsAlloc(eh_fls_free); g_eh_mode = g_eh_fls != FLS_OUT_OF_INDEXES ? 1 : 2; }
        }
        ReleaseSRWLockExclusive(&g_eh_state_lock);
    }
    if (g_eh_mode == 2) return eh_state_table(c);
    /* A small list per host thread / fiber, keyed by the Ctx as before (cxxrt_selftest.h: "throw state belongs to the
     * Ctx"): private to the fiber, so no lock and no other thread can touch it. Each state is its own allocation (a
     * pointer handed out stays valid). Beyond EH_FIBER_KEEP entries an IDLE one (nothing in flight, nothing caught, no
     * uncaught count: indistinguishable from a fresh state) that was not among the last used is given to the new Ctx:
     * contexts on the stack and contexts long gone no longer accumulate. */
    typedef struct { int n, cap, clock; EhState **e; int *used; } EhFiber;
    enum { EH_FIBER_KEEP = 64 };
    EhFiber *f = (EhFiber *)FlsGetValue(g_eh_fls);
    if (!f) {
        f = (EhFiber *)calloc(1, sizeof *f);
        if (!f) { printf("\nC++ RUNTIME: no memory for the exception state of a thread\n"); report_and_exit(3); }
        FlsSetValue(g_eh_fls, f);
    }
    f->clock++;
    for (int i = 0; i < f->n; i++) if (f->e[i]->c == c) { f->used[i] = f->clock; return f->e[i]; }
    if (f->n >= EH_FIBER_KEEP) {
        int best = -1;
        for (int i = 0; i < f->n; i++) {
            EhState *s = f->e[i];
            if (!s->in_flight && !s->caught && !s->uncaught && f->clock - f->used[i] > 8 && (best < 0 || f->used[i] < f->used[best])) best = i;
        }
        if (best >= 0) { f->e[best]->c = c; f->used[best] = f->clock; return f->e[best]; }
    }
    if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 16;
        EhState **e = (EhState **)realloc(f->e, (size_t)cap * sizeof *e);
        int *u = e ? (int *)realloc(f->used, (size_t)cap * sizeof *u) : NULL;
        if (e) f->e = e;
        if (u) f->used = u;
        if (!e || !u) { printf("\nC++ RUNTIME: no memory for the exception states of a thread\n"); report_and_exit(3); }
        f->cap = cap;
    }
    EhState *s = (EhState *)calloc(1, sizeof *s);
    if (!s) { printf("\nC++ RUNTIME: no memory for an exception state\n"); report_and_exit(3); }
    s->c = c;
    f->e[f->n] = s; f->used[f->n] = f->clock; f->n++;
    return s;
}
uint64_t eh_in_flight(Ctx *c) { return eh_state(c)->in_flight; }
