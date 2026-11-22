#ifndef CEREZA_GUEST_MEM_H
#define CEREZA_GUEST_MEM_H

#include <stdint.h>
#include <string.h>
#include "runtime_abi.h"

/* Guest memory is mapped at its real address: a guest pointer is a host pointer. */
#define DEF_MEM(bits) \
    static inline uint##bits##_t rd##bits(uint64_t a) { \
        uint##bits##_t v; \
        memcpy(&v, (const void *)(uintptr_t)a, sizeof(v)); \
        return v; \
    } \
    static inline void wr##bits(uint64_t a, uint##bits##_t v) { \
        memcpy((void *)(uintptr_t)a, &v, sizeof(v)); \
    }

DEF_MEM(8)
DEF_MEM(16)
DEF_MEM(32)
DEF_MEM(64)
#undef DEF_MEM

/* STXR helpers: store only if location matches LDXR. Returns 0 on success. */
#define DEF_STX(bits) \
    static inline uint32_t stx##bits(Ctx *c, uint64_t a, uint##bits##_t v) { \
        if (c->ex_addr != a) { \
            stx_diag(c, a, 0, 0, v, -bits); \
            return 1; \
        } \
        c->ex_addr = ~0ull; \
        if (__sync_bool_compare_and_swap((uint##bits##_t *)(uintptr_t)a, (uint##bits##_t)c->ex_val, v)) { \
            c->ex_fail = 0; \
            return 0; \
        } \
        uint##bits##_t seen; \
        memcpy(&seen, (const void *)(uintptr_t)a, sizeof(seen)); \
        stx_diag(c, a, c->ex_val, seen, v, bits); \
        return 1; \
    }

DEF_STX(8)
DEF_STX(16)
DEF_STX(32)
DEF_STX(64)
#undef DEF_STX

static inline V128 rdv(uint64_t a, int n) {
    V128 v;
    v.d[0] = 0;
    v.d[1] = 0;
    memcpy(&v, (const void *)(uintptr_t)a, (size_t)n);
    return v;
}

static inline void wrv(uint64_t a, const V128 *v, int n) {
    memcpy((void *)(uintptr_t)a, v, (size_t)n);
}

static inline void vzero(V128 *v) {
    v->d[0] = 0;
    v->d[1] = 0;
}

#endif /* CEREZA_GUEST_MEM_H */
