/* Internal contract of the C++ ABI runtime (cxxrt_*.c).
 *
 * Only POD declarations, shared state and prototypes: no logic, no guest
 * memory access, no guest offsets. The public interfaces stay in hostrt.h
 * (guest regions / imports) and eh_runtime.h (unwinder). A module never
 * includes another module's .c. See docs/cxxrt-modules.md. */
#ifndef CEREZA_CXXRT_INTERNAL_H
#define CEREZA_CXXRT_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"
#include "eh_runtime.h"

/* ---- macros shared by every unit (were at the top of nncxxrt.c) */
#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P64(p) ((uint64_t)(uintptr_t)(p))

#define RD_CHANGES 256
#define EXC_MAGIC 0x43584345584e4e21ull
#define UW_CLASS  0x434c4e47432b2b00ull

enum { TI_OTHER, TI_CLASS, TI_SI, TI_VMI };

/* ---- POD layouts shared across units */
typedef struct {
    volatile LONG64 refs;
    uint64_t type, dtor;
    uint64_t magic, size;
    uint64_t next;
    int32_t handlers, selector;
    uint64_t action, lsda, catch_temp;
    uint64_t adjusted;
    uint64_t primary;
    uint64_t uw_class, uw_cleanup, uw_private[2];
} ExcHeader;

typedef struct { Ctx *c; uint64_t in_flight, caught; int uncaught; } EhState;

/* ---- shared tables / state (one definition, in the owning unit) */
extern uint64_t g_vt_class[12], g_vt_si[12], g_vt_vmi[12], g_vt_fund[12], g_vt_ptr[12];
extern uint64_t g_ti_exception[2];
extern uint64_t g_vt_out_of_range[5];
extern uint64_t g_ti_out_of_range[3], g_ti_bad_alloc[3], g_ti_logic_error[3];
extern volatile LONG64 g_rd_asked, g_rd_kept;
extern int g_rd_nocache, g_rd_forget_all;

/* ---- cxxrt_mem.c */
uint64_t cxxrt_main_symbol(const char *name);
void cxxrt_readable_report(FILE *out);
int cxxrt_readable(uint64_t p, size_t n);
uint64_t cxxrt_call(Ctx *c, uint64_t addr, uint64_t a0, uint64_t a1, uint64_t a2);
void cxxrt_guest_delete(Ctx *c, uint64_t p);
void cxxrt_print_guest_stack(void);
void fatal(Ctx *c, const char *fmt, ...);

/* ---- cxxrt_rtti.c */
int ti_kind(uint64_t ti);
int ti_same(uint64_t a, uint64_t b);
uint64_t ti_upcast(uint64_t ti, uint64_t obj, uint64_t target);
const char *cxxrt_type_name(uint64_t ti);
uint64_t cxxrt_dynamic_cast(uint64_t sub, uint64_t src, uint64_t dst);

/* ---- cxxrt_ehobj.c */
ExcHeader *exc_header(uint64_t obj);
uint64_t exc_object(uint64_t obj);
void exc_free(uint64_t obj);
uint64_t cxxrt_allocate_exception(size_t size);
void cxxrt_exception_init(uint64_t obj, uint64_t type, uint64_t dtor);
void cxxrt_exception_release(Ctx *c, uint64_t obj);

/* ---- cxxrt_ehstate.c */
EhState *eh_state(Ctx *c);

/* ---- cxxrt_ehimage.c */
uint64_t rd_uleb(uint64_t *p);
int64_t rd_sleb(uint64_t *p);
uint64_t rd_enc(uint64_t *p, int enc, uint64_t datarel);
void eh_bind_main(void);

/* ---- cxxrt_ehflow.c */
void eh_raise(Ctx *c, uint64_t exc, int reason, const char *how);
void cxxrt_throw_report(Ctx *c, const char *how, uint64_t obj, uint64_t type);

/* ---- cxxrt_abi.c */
uint64_t cxxrt_refstring_new(const char *s, size_t n);
uint64_t cxxrt_ti_logic_error(void);
uint64_t cxxrt_ti_exception(void);
uint64_t cxxrt_vt_logic_error(void);
uint64_t cxxrt_class_ti_vptr(int kind);
void cxxrt_throw_ios_failure(Ctx *c, const char *msg);
void cxxrt_install_data(void);
void cxxrt_register_abi_imports(void);

/* ---- supplied by other subsystems */
void cxx_string_init(Ctx *c, uint64_t str, const char *p, size_t n);
void libc2_install_data(void);
void cxxlib_install_data(void);
void register_libc2_imports(void);
void register_cxxlib_imports(void);

#endif /* CEREZA_CXXRT_INTERNAL_H */
