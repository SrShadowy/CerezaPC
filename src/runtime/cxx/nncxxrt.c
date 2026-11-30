/* C++ ABI runtime (libc++abi's role): exceptions, guard variables, RTTI support, the exception classes of
 * <exception>/<stdexcept>/<new>/<typeinfo>, and the DATA symbols the game imports from the C++ runtime
 * (vtables and typeinfo objects), built as host tables laid out per the Itanium C++ ABI.
 *
 * Sources of each layout: [sdk] = read from the real SDK module (binaries\13.0.4\sdk.elf; `python sdkdata.py
 * <symbol>` dumps a data object with its relocations, `python sdkdis.py <symbol>` disassembles a function).
 *
 * EXCEPTIONS: upstream measured Smash's main, where every throw ends in std::terminate except inside a few
 * `catch (...)` regions; our main has no LSDA at all (finding 20), so the same holds for every throw here.
 *
 * What is implemented here: the exception RUNTIME (interface and flow in eh_runtime.h): exception objects with
 * libc++abi's header layout, per-context throw state, __cxa_throw / rethrow / begin_catch / end_catch / _Unwind_Resume /
 * exception_ptr with their real semantics, the personality as a query over the guest's own LSDA tables (catch clauses
 * with base-class matching, catch (...), exception specifications, clean-ups), and the table of loaded images.
 * Transferring control to a landing pad is the unwinder's job (nnunwind.c, installed with eh_set_unwinder). Without an
 * unwinder every throw ends as std::terminate does: a report (type, what(), guest call stack) and exit code 3.
 *
 * This file is now only the orchestrator: the implementation is split into cxxrt_mem.c, cxxrt_rtti.c,
 * cxxrt_ehobj.c, cxxrt_ehstate.c, cxxrt_ehimage.c, cxxrt_ehflow.c and cxxrt_abi.c, with one shared
 * contract cxxrt_internal.h. See docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

static void cxxrt_selftest(void);

void register_cxxrt_imports(void) {
    cxxrt_register_abi_imports();
    register_cxxlib_imports();
    register_libc2_imports();
    if (!eh_register_image(GUEST_BASE, 0x7500000ull, 0)) printf("nncxxrt: the exception tables of main were not found\n");
    eh_bind_main();
    const char *path = getenv("WT_DUMP_UNREG_FINAL");      /* every import that has no handler after ALL registrations */
    if (path && path[0]) {
        FILE *f = fopen(path, "w");
        for (int i = 0; f && i < dyn_sym_count; i++)
            if (!dyn_syms[i].defined && dyn_syms[i].name[0] && !import_lookup(dyn_syms[i].name)) fprintf(f, "%d %s\n", (int)(import_address(i) != IMPORT_BASE + (uint64_t)i * IMPORT_SLOT), dyn_syms[i].name);
        if (f) fclose(f);
    }
    if (getenv("WT_CXXRT_SELFTEST")) cxxrt_selftest();
}

#include "cxxrt_selftest.h"
