/* Personality query, std::terminate, raise and the Itanium throw entry points.
 * Split out of the old nncxxrt.c; see docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

/* ---- personality: the LSDA of the function, read as libc++abi's __gxx_personality_v0 reads it */
static int type_catches(uint64_t catch_ti, uint64_t thrown_ti, uint64_t obj, uint64_t *adjusted) {
    *adjusted = obj;
    if (!catch_ti || ti_same(catch_ti, thrown_ti)) return 1;                          /* catch (...) or the same type */
    uint64_t base = ti_upcast(thrown_ti, obj, catch_ti);                              /* a unique base class */
    if (base) { *adjusted = base; return 1; }
    return 0;
}
int eh_personality(Ctx *c, uint64_t call_pc, uint64_t exception, EhPad *out) {
    ExcHeader *h = exc_header(exception);
    (void)c;
    memset(out, 0, sizeof *out);
    out->exception = exception;
    if (!eh_find_function(call_pc, &out->function) || !out->function.lsda) return EH_NONE;
    uint64_t p = out->function.lsda, func = out->function.start;
    int lp_enc = rd8(p++);
    uint64_t lp_start = lp_enc != 0xff ? rd_enc(&p, lp_enc, 0) : func;
    int tt_enc = rd8(p++);
    uint64_t tt_base = 0;
    if (tt_enc != 0xff) { uint64_t off = rd_uleb(&p); tt_base = p + off; }
    int cs_enc = rd8(p++);
    uint64_t cs_len = rd_uleb(&p), cs_end = p + cs_len, lp = 0, action = 0;
    int found = 0;
    while (p < cs_end) {
        uint64_t s = rd_enc(&p, cs_enc & 0x0f, 0), l = rd_enc(&p, cs_enc & 0x0f, 0), pad = rd_enc(&p, cs_enc & 0x0f, 0), act = rd_uleb(&p);
        if (call_pc - func >= s && call_pc - func < s + l) { lp = pad; action = act; found = 1; break; }
        if (call_pc - func < s) break;
    }
    if (!found || !lp) return EH_NONE;
    out->landing_pad = lp_start + lp;
    out->adjusted = exc_object(exception);
    if (!action) { out->kind = EH_CLEANUP; return EH_CLEANUP; }
    uint64_t thrown = h ? h->type : 0, obj = exc_object(exception);
    int tt_size = (tt_enc & 0x0f) == 0x03 || (tt_enc & 0x0f) == 0x0b ? 4 : (tt_enc & 0x0f) == 0x02 || (tt_enc & 0x0f) == 0x0a ? 2 : 8;
    int cleanup = 0;
    for (uint64_t a = cs_end + action - 1;;) {
        uint64_t q = a;
        int64_t filter = rd_sleb(&q);
        uint64_t next_at = q;
        int64_t next = rd_sleb(&q);
        if (filter > 0) {                                                             /* catch clause */
            uint64_t tp = tt_base - (uint64_t)filter * (uint64_t)tt_size;
            uint64_t catch_ti = rd_enc(&tp, tt_enc, 0);
            if (!h && catch_ti) { /* an exception of unknown origin only matches catch (...) */ }
            else if (type_catches(catch_ti, thrown, obj, &out->adjusted)) { out->selector = filter; out->kind = EH_HANDLER; return EH_HANDLER; }
        } else if (filter < 0) {                                                      /* exception specification: a list of allowed types */
            uint64_t list = tt_base + (uint64_t)(-filter - 1), adj;
            int allowed = 0;
            for (;;) {
                uint64_t index = rd_uleb(&list);
                if (!index) break;
                uint64_t tp = tt_base - index * (uint64_t)tt_size;
                if (type_catches(rd_enc(&tp, tt_enc, 0), thrown, obj, &adj)) { allowed = 1; break; }
            }
            if (!allowed) { out->selector = filter; out->adjusted = obj; out->kind = EH_HANDLER; return EH_HANDLER; }
        } else cleanup = 1;
        if (!next) break;
        a = next_at + (uint64_t)next;
    }
    if (cleanup) { out->kind = EH_CLEANUP; return EH_CLEANUP; }
    out->landing_pad = 0;
    return EH_NONE;
}
void eh_enter_pad(Ctx *c, const EhPad *pad) {
    ExcHeader *h = exc_header(pad->exception);
    if (h) { h->adjusted = pad->adjusted; h->selector = (int32_t)pad->selector; h->lsda = pad->function.lsda; }
    eh_state(c)->in_flight = 0;
    c->x[0] = pad->exception - 0x20;
    c->x[1] = (uint64_t)pad->selector;
}

uint64_t g_ti_exception[2];
void eh_terminate(Ctx *c, const char *why) {
    EhState *st = eh_state(c);
    uint64_t exc = st->in_flight ? st->in_flight : st->caught;
    ExcHeader *h = exc_header(exc);
    uint64_t obj = exc_object(exc), type = h ? h->type : 0;
    st->in_flight = 0;
    printf("\nstd::terminate: %s (guest caller 0x%llx, last function f_%llx)\n", why, (unsigned long long)c->x[30] - 4, (unsigned long long)c->fn);
    trace_printf("std::terminate: %s (guest caller 0x%llx)\n", why, (unsigned long long)c->x[30] - 4);
    if (h) {
        const char *what = NULL;
        char extra[160] = "";
        printf("  exception type: %s\n", cxxrt_type_name(type));
        trace_printf("  exception type: %s\n", cxxrt_type_name(type));
        uint64_t base = ti_upcast(type, obj, P64(g_ti_exception));
        if (base && cxxrt_readable(base, 8) && cxxrt_readable(rd64(base), 0x18)) {
            uint64_t w = cxxrt_call(c, rd64(rd64(base) + 0x10), base, 0, 0);          /* virtual const char *what() const */
            if (cxxrt_readable(w, 1)) what = (const char *)(uintptr_t)w;
        } else {
            int n = snprintf(extra, sizeof extra, "  object (%llu bytes):", (unsigned long long)h->size);
            for (uint64_t i = 0; i + 8 <= h->size && i < 32; i += 8) n += snprintf(extra + n, sizeof extra - (size_t)n, " %016llx", (unsigned long long)rd64(obj + i));
            if (h->size < 8 && h->size >= 4) snprintf(extra + n, sizeof extra - (size_t)n, " %08x", rd32(obj));
        }
        if (what) { printf("  what(): %s\n", what); trace_printf("  what(): %s\n", what); }
        else if (extra[0]) { printf("%s (not derived from std::exception)\n", extra); trace_printf("%s\n", extra); }
    }
    cxxrt_print_guest_stack();
    report_and_exit(3);
}
static EhRaiseFn g_eh_raise;
void eh_set_unwinder(EhRaiseFn raise) { g_eh_raise = raise; }
void eh_raise(Ctx *c, uint64_t exc, int reason, const char *how) {
    EhState *st = eh_state(c);
    st->in_flight = exc;
    if (g_eh_raise) g_eh_raise(c, reason);
    if (st->in_flight) {
        char why[160];
        snprintf(why, sizeof why, g_eh_raise ? "%s: no handler was found" : "%s: no unwinder is installed in this build, so no handler can run", how);
        eh_terminate(c, why);
    }
}
void eh_throw(Ctx *c, uint64_t exception, uint64_t type, uint64_t dtor) {
    ExcHeader *h = exc_header(exception);
    if (!h) { printf("\nC++ RUNTIME: throw of an object at 0x%llx that __cxa_allocate_exception did not create\n", (unsigned long long)exception); cxxrt_print_guest_stack(); report_and_exit(3); }
    h->type = type; h->dtor = dtor; h->refs = 1; h->handlers = 0; h->primary = 0; h->uw_class = UW_CLASS;
    eh_state(c)->uncaught++;
    eh_raise(c, exception, EH_RAISE_THROW, "uncaught exception");
}
/* Used by nncxxlib.c: throw an exception object prepared with cxxrt_exception_init, or stop when there is none. */
void cxxrt_throw_report(Ctx *c, const char *how, uint64_t obj, uint64_t type) {
    ExcHeader *h = exc_header(obj);
    if (h) eh_throw(c, obj, type, h->dtor);
    else eh_terminate(c, how);
}
