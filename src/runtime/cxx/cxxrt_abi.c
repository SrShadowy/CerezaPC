/* Itanium ABI entry points, guard variables, the standard exception classes,
 * their vtables/typeinfo tables and the two import tables that bind them.
 * Split out of the old nncxxrt.c; see docs/cxxrt-modules.md.
 *
 * The four tables below are shared with cxxrt_selftest.h (included by the
 * orchestrator). The original file declared g_vt_out_of_range / g_ti_out_of_range
 * twice as tentative definitions; here each has exactly one definition. */
#include "cxxrt_internal.h"

uint64_t g_vt_out_of_range[5], g_ti_out_of_range[3], g_ti_bad_alloc[3], g_ti_logic_error[3];

static void abi_allocate_exception(Ctx *c) { RET(cxxrt_allocate_exception((size_t)A0)); }
static void abi_free_exception(Ctx *c) { exc_free(A0); }
static void abi_throw(Ctx *c) { eh_throw(c, A0, A1, A2); }              /* (void *obj, std::type_info *type, void (*dtor)(void *)) */
static void abi_begin_catch(Ctx *c) {                                   /* (_Unwind_Exception *) -> adjusted object pointer */
    uint64_t exc = A0 + 0x20;
    ExcHeader *h = exc_header(exc);
    EhState *st = eh_state(c);
    st->in_flight = 0;
    if (!h) { RET(exc); return; }                                       /* foreign exception: nothing to track */
    h->handlers = (h->handlers < 0 ? -h->handlers : h->handlers) + 1;   /* [sdk] a rethrown exception being caught again */
    if (st->caught != exc) { h->next = st->caught; st->caught = exc; }
    if (st->uncaught > 0) st->uncaught--;
    RET(h->adjusted ? h->adjusted : exc_object(exc));
}
static void exc_drop(Ctx *c, uint64_t exc) {                            /* the reference a throw holds */
    ExcHeader *h = exc_header(exc);
    if (h && h->primary) { uint64_t primary = h->primary; exc_free(exc); cxxrt_exception_release(c, primary); }
    else cxxrt_exception_release(c, exc);
}
static void abi_end_catch(Ctx *c) {
    EhState *st = eh_state(c);
    uint64_t exc = st->caught, x0 = c->x[0], x1 = c->x[1];             /* called from clean-up code too: keep x0/x1 */
    ExcHeader *h = exc_header(exc);
    if (!h) return;
    if (h->handlers < 0) {                                              /* rethrown: it stays alive for the new handler */
        if (++h->handlers == 0) st->caught = h->next;
    } else if (--h->handlers == 0) {
        st->caught = h->next;
        exc_drop(c, exc);
    }
    c->x[0] = x0; c->x[1] = x1;
}
static void abi_rethrow(Ctx *c) {
    EhState *st = eh_state(c);
    ExcHeader *h = exc_header(st->caught);
    if (!h) eh_terminate(c, "__cxa_rethrow with no exception being handled");
    h->handlers = -h->handlers;
    st->uncaught++;
    eh_raise(c, st->caught, EH_RAISE_THROW, "uncaught rethrown exception");
}
static void abi_unwind_resume(Ctx *c) { eh_raise(c, A0 + 0x20, EH_RAISE_RESUME, "_Unwind_Resume at the outermost frame"); }
static void abi_personality(Ctx *c) { eh_terminate(c, "__gxx_personality_v0 called directly (the port's unwinder uses eh_personality)"); }
static void abi_terminate(Ctx *c) { eh_terminate(c, "std::terminate() called"); }
static void abi_pure_virtual(Ctx *c) { fatal(c, "pure virtual function called"); }
static uint64_t g_ti_bad_typeid[3], g_ti_bad_cast[3], g_vt_bad_cast[5], g_vt_bad_typeid[5], g_vt_length_error[5],
                g_ti_length_error[3];
uint64_t cxxrt_refstring_new(const char *s, size_t n);
static void throw_logic(Ctx *c, uint64_t *vt, uint64_t *ti, const char *msg) {      /* { vptr, refstring } */
    uint64_t obj = cxxrt_allocate_exception(16);
    wr64(obj, P64(&vt[2]));
    wr64(obj + 8, cxxrt_refstring_new(msg, strlen(msg)));
    eh_throw(c, obj, P64(ti), vt[2]);
}
static uint64_t g_vt_ios_failure[5], g_ti_ios_failure[3], g_ti_error_category_rt[2], g_vt_iostream_category[9], g_iostream_category[1];
/* std::ios_base::failure = system_error = { runtime_error { vptr, refstring }, error_code { int, const error_category * } };
 * libc++ throws it with make_error_code(io_errc::stream) = { 1, iostream_category() } */
void cxxrt_throw_ios_failure(Ctx *c, const char *msg) {
    char text[160];
    snprintf(text, sizeof text, "%s: unspecified iostream_category error", msg);
    uint64_t obj = cxxrt_allocate_exception(0x20);
    wr64(obj, P64(&g_vt_ios_failure[2]));
    wr64(obj + 8, cxxrt_refstring_new(text, strlen(text)));
    wr64(obj + 0x10, 1);
    wr64(obj + 0x18, P64(g_iostream_category));
    eh_throw(c, obj, P64(g_ti_ios_failure), g_vt_ios_failure[2]);
}
static void iocat_name(Ctx *c) { RET("iostream"); }
static void iocat_ret_this(Ctx *c) { RET(A0); }
static void iocat_condition(Ctx *c) { uint64_t self = A0; RET((uint32_t)A1); c->x[1] = self; }
static void iocat_equivalent_cond(Ctx *c) { RET(rd32(A2) == (uint32_t)A1 && rd64(A2 + 8) == A0); }
static void iocat_equivalent_code(Ctx *c) { RET(rd64(A1 + 8) == A0 && rd32(A1) == (uint32_t)A2); }
static void iocat_message(Ctx *c) { const char *m = (int32_t)A1 == 1 ? "unspecified iostream_category error" : "unspecified generic_category error"; cxx_string_init(c, c->x[8], m, strlen(m)); }
/* libc++ __vector_base_common / __basic_string_common ::__throw_length_error / __throw_out_of_range */
static void throw_vector_length(Ctx *c) { throw_logic(c, g_vt_length_error, g_ti_length_error, "vector"); }
static void throw_vector_range(Ctx *c) { throw_logic(c, g_vt_out_of_range, g_ti_out_of_range, "vector"); }
static void throw_string_length(Ctx *c) { throw_logic(c, g_vt_length_error, g_ti_length_error, "basic_string"); }
static void throw_string_range(Ctx *c) { throw_logic(c, g_vt_out_of_range, g_ti_out_of_range, "basic_string"); }


/* ---------------------------------------------------------------- guard variables (thread-safe static initialisation)
 * Itanium ABI: the first byte of the 64-bit guard is 1 once the object is initialised (the game tests it inline).
 * As in libc++abi the second byte marks "initialisation in progress" and the upper half records the initialising
 * thread, so other threads wait and a recursive initialisation is reported instead of deadlocking. */
static CRITICAL_SECTION g_guard_lock;
static CONDITION_VARIABLE g_guard_cv;
static INIT_ONCE g_guard_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK guard_init(PINIT_ONCE once, PVOID arg, PVOID *ctx) {
    (void)once; (void)arg; (void)ctx;
    InitializeCriticalSection(&g_guard_lock);
    InitializeConditionVariable(&g_guard_cv);
    return TRUE;
}
static void abi_guard_acquire(Ctx *c) {
    uint64_t g = A0;
    int r;
    InitOnceExecuteOnce(&g_guard_once, guard_init, NULL, NULL);
    EnterCriticalSection(&g_guard_lock);
    for (;;) {
        if (rd8(g)) { r = 0; break; }
        if (!rd8(g + 1)) { wr8(g + 1, 1); wr32(g + 4, GetCurrentThreadId()); r = 1; break; }
        if (rd32(g + 4) == GetCurrentThreadId()) {
            LeaveCriticalSection(&g_guard_lock);
            fatal(c, "recursive initialisation of the static object guarded at 0x%llx", (unsigned long long)g);
        }
        SleepConditionVariableCS(&g_guard_cv, &g_guard_lock, INFINITE);
    }
    LeaveCriticalSection(&g_guard_lock);
    RET(r);
}
static void guard_finish(uint64_t g, int done) {
    InitOnceExecuteOnce(&g_guard_once, guard_init, NULL, NULL);
    EnterCriticalSection(&g_guard_lock);
    wr32(g + 4, 0);
    wr8(g + 1, 0);
    if (done) { MemoryBarrier(); wr8(g, 1); }
    WakeAllConditionVariable(&g_guard_cv);
    LeaveCriticalSection(&g_guard_lock);
}
static void abi_guard_release(Ctx *c) { guard_finish(A0, 1); }
static void abi_guard_abort(Ctx *c) { guard_finish(A0, 0); }

/* ---------------------------------------------------------------- standard exception classes
 * [sdk] std::exception = { vptr }; vtable: ~D1, ~D0, what. std::logic_error / runtime_error = { vptr, __libcpp_refstring }
 * where the refstring is a pointer to the characters, preceded by { size_t len, size_t cap, int count } (count = extra
 * references; the destructor frees the block at chars - 0x18 when the atomic decrement goes negative). */
static uint64_t g_vt_exception[5], g_vt_bad_alloc[5], g_vt_bad_cast[5], g_vt_bad_typeid[5], g_vt_logic_error[5],
                g_vt_length_error[5], g_vt_invalid_argument[5], g_vt_runtime_error[5];
static uint64_t g_ti_runtime_error[3], g_ti_length_error[3], g_ti_invalid_argument[3],
                g_ti_system_error[3], g_ti_ios_failure[3], g_ti_streambuf[2], g_ti_shared_count[2],
                g_ti_shared_weak_count[5], g_ti_bool[2], g_ti_float[2], g_ti_int[2], g_ti_uint[2];
uint64_t cxxrt_ti_logic_error(void) { return P64(g_ti_logic_error); }
uint64_t cxxrt_ti_exception(void) { return P64(g_ti_exception); }
uint64_t cxxrt_vt_logic_error(void) { return P64(&g_vt_logic_error[2]); }
uint64_t cxxrt_class_ti_vptr(int kind) { return kind == TI_SI ? P64(&g_vt_si[2]) : kind == TI_VMI ? P64(&g_vt_vmi[2]) : P64(&g_vt_class[2]); }

uint64_t cxxrt_refstring_new(const char *s, size_t n) {
    uint64_t *rep = malloc(0x18 + n + 1);
    rep[0] = n; rep[1] = n; rep[2] = 0;
    memcpy(rep + 3, s, n);
    ((char *)(rep + 3))[n] = 0;
    return P64(rep + 3);
}
static void refstring_addref(uint64_t s) { if (s) InterlockedIncrement((volatile LONG *)(uintptr_t)(s - 8)); }
static void refstring_release(uint64_t s) { if (s && InterlockedDecrement((volatile LONG *)(uintptr_t)(s - 8)) < 0) free((void *)(uintptr_t)(s - 0x18)); }

static void exc_dtor(Ctx *c) { RET(A0); }                                      /* ~exception, ~bad_alloc, ~bad_cast (D1/D2) */
static void exc_dtor_delete(Ctx *c) { cxxrt_guest_delete(c, A0); }             /* D0 */
static void exc_what(Ctx *c) { RET("std::exception"); }
static void bad_alloc_what(Ctx *c) { RET("std::bad_alloc"); }
static void bad_cast_what(Ctx *c) { RET("std::bad_cast"); }
static void bad_typeid_what(Ctx *c) { RET("std::bad_typeid"); }
static void logic_ctor_cstr(Ctx *c) {
    uint64_t self = A0;
    const char *s = (const char *)(uintptr_t)A1;
    wr64(self, P64(&g_vt_logic_error[2]));
    wr64(self + 8, cxxrt_refstring_new(s, strlen(s)));
    RET(self);
}
static void logic_ctor_copy(Ctx *c) {
    uint64_t self = A0, s = rd64(A1 + 8);
    wr64(self, P64(&g_vt_logic_error[2]));
    wr64(self + 8, s);
    refstring_addref(s);
    RET(self);
}
static void logic_dtor(Ctx *c) { uint64_t self = A0; refstring_release(rd64(self + 8)); wr64(self + 8, 0); RET(self); }
static void logic_dtor_delete(Ctx *c) { uint64_t self = A0; refstring_release(rd64(self + 8)); cxxrt_guest_delete(c, self); }
static void logic_what(Ctx *c) { RET(rd64(A0 + 8)); }
static void ti_virtual_trap(Ctx *c) { fatal(c, "a virtual function of a std::type_info object was called (%s)", hostfn_current_name()); }

static void make_vtable(uint64_t *vt, uint64_t *ti, const char *cls, ImportFn d1, ImportFn d0, ImportFn what) {
    char name[72];
    vt[0] = 0;
    vt[1] = P64(ti);
    snprintf(name, sizeof name, "%s::~%s [D1]", cls, cls); vt[2] = hostfn_address(name, d1);
    snprintf(name, sizeof name, "%s::~%s [D0]", cls, cls); vt[3] = hostfn_address(name, d0);
    snprintf(name, sizeof name, "%s::what", cls); vt[4] = hostfn_address(name, what);
}
static void make_ti(uint64_t *ti, int kind, const char *name, uint64_t *base) {
    ti[0] = kind == TI_SI ? P64(&g_vt_si[2]) : kind == TI_VMI ? P64(&g_vt_vmi[2]) : kind == TI_CLASS ? P64(&g_vt_class[2]) : P64(&g_vt_fund[2]);
    ti[1] = P64(name);
    if (kind == TI_SI) ti[2] = P64(base);
}

void cxxrt_install_data(void) {
    static const struct { uint64_t *vt; const char *name; } kinds[] = {
        {g_vt_class, "__class_type_info"}, {g_vt_si, "__si_class_type_info"}, {g_vt_vmi, "__vmi_class_type_info"},
        {g_vt_fund, "__fundamental_type_info"}, {g_vt_ptr, "__pointer_type_info"},
    };
    for (int k = 0; k < 5; k++)
        for (int i = 2; i < 12; i++) {
            char name[72];
            snprintf(name, sizeof name, "%s virtual #%d", kinds[k].name, i - 2);
            kinds[k].vt[i] = hostfn_address(name, ti_virtual_trap);
        }
    import_set_address("_ZTVN10__cxxabiv117__class_type_infoE", g_vt_class);
    import_set_address("_ZTVN10__cxxabiv120__si_class_type_infoE", g_vt_si);
    import_set_address("_ZTVN10__cxxabiv121__vmi_class_type_infoE", g_vt_vmi);
    import_set_address("_ZTVN10__cxxabiv123__fundamental_type_infoE", g_vt_fund);
    import_set_address("_ZTVN10__cxxabiv119__pointer_type_infoE", g_vt_ptr);

    /* [sdk] the hierarchy and the name strings are those of the SDK's typeinfo objects */
    make_ti(g_ti_exception, TI_CLASS, "St9exception", NULL);
    make_ti(g_ti_logic_error, TI_SI, "St11logic_error", g_ti_exception);
    make_ti(g_ti_runtime_error, TI_SI, "St13runtime_error", g_ti_exception);
    make_ti(g_ti_out_of_range, TI_SI, "St12out_of_range", g_ti_logic_error);
    make_ti(g_ti_length_error, TI_SI, "St12length_error", g_ti_logic_error);
    make_ti(g_ti_invalid_argument, TI_SI, "St16invalid_argument", g_ti_logic_error);
    make_ti(g_ti_bad_alloc, TI_SI, "St9bad_alloc", g_ti_exception);
    make_ti(g_ti_bad_cast, TI_SI, "St8bad_cast", g_ti_exception);
    make_ti(g_ti_bad_typeid, TI_SI, "St10bad_typeid", g_ti_exception);
    make_ti(g_ti_system_error, TI_SI, "NSt3__112system_errorE", g_ti_runtime_error);
    make_ti(g_ti_ios_failure, TI_SI, "NSt3__18ios_base7failureE", g_ti_system_error);
    make_ti(g_ti_streambuf, TI_CLASS, "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE", NULL);
    make_ti(g_ti_shared_count, TI_CLASS, "NSt3__114__shared_countE", NULL);
    make_ti(g_ti_shared_weak_count, TI_VMI, "NSt3__119__shared_weak_countE", NULL);
    g_ti_shared_weak_count[2] = 0x0000000100000000ull;                 /* flags 0, one base */
    g_ti_shared_weak_count[3] = P64(g_ti_shared_count);
    g_ti_shared_weak_count[4] = 0;                                     /* offset 0, not public, not virtual */
    make_ti(g_ti_bool, TI_OTHER, "b", NULL); make_ti(g_ti_float, TI_OTHER, "f", NULL);
    make_ti(g_ti_int, TI_OTHER, "i", NULL); make_ti(g_ti_uint, TI_OTHER, "j", NULL);
    import_set_address("_ZTISt9exception", g_ti_exception);
    import_set_address("_ZTISt11logic_error", g_ti_logic_error);
    import_set_address("_ZTISt13runtime_error", g_ti_runtime_error);
    import_set_address("_ZTISt12out_of_range", g_ti_out_of_range);
    import_set_address("_ZTISt12length_error", g_ti_length_error);
    import_set_address("_ZTISt16invalid_argument", g_ti_invalid_argument);
    import_set_address("_ZTISt9bad_alloc", g_ti_bad_alloc);
    import_set_address("_ZTISt8bad_cast", g_ti_bad_cast);
    import_set_address("_ZTISt10bad_typeid", g_ti_bad_typeid);
    import_set_address("_ZTINSt3__112system_errorE", g_ti_system_error);
    import_set_address("_ZTINSt3__18ios_base7failureE", g_ti_ios_failure);
    import_set_address("_ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE", g_ti_streambuf);
    import_set_address("_ZTINSt3__119__shared_weak_countE", g_ti_shared_weak_count);
    import_set_address("_ZTIb", g_ti_bool); import_set_address("_ZTIf", g_ti_float);
    import_set_address("_ZTIi", g_ti_int); import_set_address("_ZTIj", g_ti_uint);

    /* [sdk] _ZTVSt9exception / _ZTVSt12out_of_range / _ZTVSt12length_error: { 0, typeinfo, D1, D0, what } */
    make_vtable(g_vt_exception, g_ti_exception, "std::exception", exc_dtor, exc_dtor_delete, exc_what);
    make_vtable(g_vt_bad_alloc, g_ti_bad_alloc, "std::bad_alloc", exc_dtor, exc_dtor_delete, bad_alloc_what);
    make_vtable(g_vt_bad_cast, g_ti_bad_cast, "std::bad_cast", exc_dtor, exc_dtor_delete, bad_cast_what);
    make_vtable(g_vt_bad_typeid, g_ti_bad_typeid, "std::bad_typeid", exc_dtor, exc_dtor_delete, bad_typeid_what);
    make_vtable(g_vt_logic_error, g_ti_logic_error, "std::logic_error", logic_dtor, logic_dtor_delete, logic_what);
    make_vtable(g_vt_runtime_error, g_ti_runtime_error, "std::runtime_error", logic_dtor, logic_dtor_delete, logic_what);
    make_vtable(g_vt_out_of_range, g_ti_out_of_range, "std::out_of_range", logic_dtor, logic_dtor_delete, logic_what);
    make_vtable(g_vt_length_error, g_ti_length_error, "std::length_error", logic_dtor, logic_dtor_delete, logic_what);
    make_vtable(g_vt_ios_failure, g_ti_ios_failure, "std::ios_base::failure", logic_dtor, logic_dtor_delete, logic_what);
    make_ti(g_ti_error_category_rt, TI_CLASS, "NSt3__114error_categoryE", NULL);
    g_vt_iostream_category[0] = 0; g_vt_iostream_category[1] = P64(g_ti_error_category_rt);
    g_vt_iostream_category[2] = hostfn_address("iostream_category::~ [D1]", iocat_ret_this);
    g_vt_iostream_category[3] = hostfn_address("iostream_category::~ [D0]", iocat_ret_this);
    g_vt_iostream_category[4] = hostfn_address("iostream_category::name", iocat_name);
    g_vt_iostream_category[5] = hostfn_address("iostream_category::default_error_condition", iocat_condition);
    g_vt_iostream_category[6] = hostfn_address("iostream_category::equivalent(int, error_condition)", iocat_equivalent_cond);
    g_vt_iostream_category[7] = hostfn_address("iostream_category::equivalent(error_code, int)", iocat_equivalent_code);
    g_vt_iostream_category[8] = hostfn_address("iostream_category::message", iocat_message);
    g_iostream_category[0] = P64(&g_vt_iostream_category[2]);
    make_vtable(g_vt_invalid_argument, g_ti_invalid_argument, "std::invalid_argument", logic_dtor, logic_dtor_delete, logic_what);
    import_set_address("_ZTVSt9exception", g_vt_exception);
    import_set_address("_ZTVSt9bad_alloc", g_vt_bad_alloc);
    import_set_address("_ZTVSt8bad_cast", g_vt_bad_cast);
    import_set_address("_ZTVSt11logic_error", g_vt_logic_error);
    import_set_address("_ZTVSt13runtime_error", g_vt_runtime_error);
    import_set_address("_ZTVSt12out_of_range", g_vt_out_of_range);
    import_set_address("_ZTVSt12length_error", g_vt_length_error);
    import_set_address("_ZTVSt16invalid_argument", g_vt_invalid_argument);

    libc2_install_data();
    cxxlib_install_data();
}

/* Replace what an earlier file registered: these were placeholders (not thread-safe guards in boot.c). */
static const ImportDef cxxrt_replace[] = {
    {"__cxa_guard_acquire", abi_guard_acquire}, {"__cxa_guard_release", abi_guard_release}, {"__cxa_guard_abort", abi_guard_abort},
    /* libcxx.c had these as traps: they construct and throw std::length_error / std::out_of_range */
    {"_ZNKSt3__120__vector_base_commonILb1EE20__throw_length_errorEv", throw_vector_length},
    {"_ZNKSt3__120__vector_base_commonILb1EE20__throw_out_of_rangeEv", throw_vector_range},
    {"_ZNKSt3__121__basic_string_commonILb1EE20__throw_length_errorEv", throw_string_length},
    {"_ZNKSt3__121__basic_string_commonILb1EE20__throw_out_of_rangeEv", throw_string_range},
};
/* Installed only where nothing else provides the function. */
static const ImportDef cxxrt_fill[] = {
    {"__cxa_allocate_exception", abi_allocate_exception}, {"__cxa_free_exception", abi_free_exception}, {"__cxa_throw", abi_throw},
    {"__cxa_begin_catch", abi_begin_catch}, {"__cxa_end_catch", abi_end_catch}, {"__cxa_rethrow", abi_rethrow},
    {"_Unwind_Resume", abi_unwind_resume}, {"__gxx_personality_v0", abi_personality},
    {"_ZSt9terminatev", abi_terminate}, {"__cxa_pure_virtual", abi_pure_virtual},
      {"_ZNSt9exceptionD2Ev", exc_dtor}, {"_ZNKSt9exception4whatEv", exc_what},
    {"_ZNSt11logic_errorC2EPKc", logic_ctor_cstr},
    {"_ZNSt11logic_errorC2ERKS_", logic_ctor_copy},
    {"_ZNSt12out_of_rangeD1Ev", logic_dtor},
    {"_ZNSt12length_errorD1Ev", logic_dtor},
};

/* The two registrations that belong to this module; register_cxxrt_imports()
 * (nncxxrt.c) calls this first, then the rest in the original order. */
void cxxrt_register_abi_imports(void) {
    register_imports(cxxrt_replace, (int)(sizeof cxxrt_replace / sizeof cxxrt_replace[0]));
    for (int i = 0; i < (int)(sizeof cxxrt_fill / sizeof cxxrt_fill[0]); i++)
        if (!import_lookup(cxxrt_fill[i].name)) register_imports(&cxxrt_fill[i], 1);
}
