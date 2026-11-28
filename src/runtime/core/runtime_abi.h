#ifndef CEREZA_RUNTIME_ABI_H
#define CEREZA_RUNTIME_ABI_H

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32) || defined(__CYGWIN__)
  #define DLLEXPORT __declspec(dllexport)
  #define DLLIMPORT __declspec(dllimport)
  #define WEAK_FN
#else
  #define DLLEXPORT __attribute__((visibility("default")))
  #define DLLIMPORT
  #define WEAK_FN __attribute__((weak))
#endif

#ifndef B3_FN
  #define B3_FN WEAK_FN
#endif

typedef union {
    uint8_t b[16];
    uint16_t h[8];
    uint32_t w[4];
    uint64_t d[2];
    float f[4];
    double df[2];
} V128;

typedef struct {
    uint64_t x[32];          /* x[31] is SP */
    V128 v[32];
    uint32_t N, Z, C, V;
    uint64_t tpidr;
    uint64_t ex_addr, ex_val;    /* exclusive monitor: address and value seen by the last LDXR */
    uint64_t ex_val2;            /* [Recomps#1] high half seen by the last LDXP of two X registers (rt_ext.h) */
    uint64_t ex_fail;            /* consecutive failed STXR, for diagnostics */
    uint64_t fn;                 /* entry address of the lifted function entered most recently */
    const char *in_import;       /* name of the host import currently executing on this context, or NULL */
    uint64_t import_from;        /* guest return address of that import call */
} Ctx;

typedef struct { uint64_t addr; void (*fn)(Ctx *); } FnEntry;
typedef struct { const char *name; uint64_t value; int defined; } DynSym;

extern const FnEntry fn_table[];
extern const int fn_table_count;
extern const DynSym dyn_syms[];
extern const int dyn_sym_count;

void call_indirect(Ctx *c, uint64_t addr);
void host_import(Ctx *c, int sym);
void guest_trap(const char *what, uint64_t addr);
void guest_unimpl(uint64_t pc, uint32_t insn, const char *what);
void guest_svc(Ctx *c, uint32_t number);
void stx_diag(Ctx *c, uint64_t a, uint64_t expected, uint64_t seen, uint64_t v, int bits);

#endif /* CEREZA_RUNTIME_ABI_H */
