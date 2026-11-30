/* ---------------------------------------------------------------- RTTI
 * [sdk] typeinfo objects: { vptr = <kind table> + 0x10, const char *name } ; __si_class_type_info adds { base } ;
 * __vmi_class_type_info adds { u32 flags, u32 base_count, { base, long offset_flags }} with offset = offset_flags >> 8,
 * bit 0 = virtual (then the offset indexes the vtable), bit 1 = public. The kind is recognised by the vptr, so each
 * imported __cxxabiv1 table has its own address; their virtual functions are never called by the game. */
/* Split out of the old nncxxrt.c; see docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

uint64_t g_vt_class[12], g_vt_si[12], g_vt_vmi[12], g_vt_fund[12], g_vt_ptr[12];
int ti_kind(uint64_t ti) {
    if (!cxxrt_readable(ti, 16)) return TI_OTHER;
    uint64_t v = rd64(ti);
    return v == P64(&g_vt_class[2]) ? TI_CLASS : v == P64(&g_vt_si[2]) ? TI_SI : v == P64(&g_vt_vmi[2]) ? TI_VMI : TI_OTHER;
}
const char *cxxrt_type_name(uint64_t ti) {
    if (!cxxrt_readable(ti, 16)) return "?";
    uint64_t n = rd64(ti + 8) & 0x7fffffffffffffffull;       /* the top bit marks a non-unique name */
    return cxxrt_readable(n, 2) ? (const char *)(uintptr_t)n : "?";
}
int ti_same(uint64_t a, uint64_t b) { return a == b || (a && b && strcmp(cxxrt_type_name(a), cxxrt_type_name(b)) == 0); }
/* Collects the addresses of every `target` sub-object inside the object of dynamic type `ti` at `addr`. */
static void ti_collect(uint64_t ti, uint64_t addr, uint64_t target, uint64_t *out, int *n, int max, int depth) {
    if (depth > 16) return;
    if (ti_same(ti, target)) {
        for (int i = 0; i < *n; i++) if (out[i] == addr) return;      /* a shared virtual base is one sub-object */
        if (*n < max) out[(*n)++] = addr;
        return;
    }
    int kind = ti_kind(ti);
    if (kind == TI_SI) ti_collect(rd64(ti + 16), addr, target, out, n, max, depth + 1);
    else if (kind == TI_VMI) {
        uint32_t count = rd32(ti + 20);
        for (uint32_t i = 0; i < count && i < 64; i++) {
            uint64_t base = rd64(ti + 24 + 16ull * i);
            int64_t of = (int64_t)rd64(ti + 32 + 16ull * i), off = of >> 8;
            if (of & 1) {                                              /* virtual base: its offset is in the vtable */
                if (!cxxrt_readable(addr, 8) || !cxxrt_readable(rd64(addr) + (uint64_t)off, 8)) continue;
                off = (int64_t)rd64(rd64(addr) + (uint64_t)off);
            }
            ti_collect(base, addr + (uint64_t)off, target, out, n, max, depth + 1);
        }
    }
}
/* Address of the unique `target` base of an object, or 0. */
uint64_t ti_upcast(uint64_t ti, uint64_t obj, uint64_t target) {
    uint64_t found[8];
    int n = 0;
    ti_collect(ti, obj, target, found, &n, 8, 0);
    return n == 1 ? found[0] : 0;
}
/* void *__dynamic_cast(const void *sub, const type_info *src, const type_info *dst, ptrdiff_t src2dst):
 * down-casts and cross-casts over single, multiple and virtual inheritance; access (public/private) is not checked. */
uint64_t cxxrt_dynamic_cast(uint64_t sub, uint64_t src, uint64_t dst) {
    if (!sub) return 0;
    uint64_t vptr = rd64(sub), whole = sub + rd64(vptr - 16), dyn = rd64(vptr - 8);
    uint64_t dsts[16], srcs[16];
    int nd = 0, ns = 0, hits = 0;
    uint64_t hit = 0;
    ti_collect(dyn, whole, dst, dsts, &nd, 16, 0);
    for (int i = 0; i < nd; i++) {                                     /* a dst object that contains this src sub-object */
        ns = 0;
        ti_collect(dst, dsts[i], src, srcs, &ns, 16, 0);
        for (int k = 0; k < ns; k++) if (srcs[k] == sub) { hit = dsts[i]; hits++; break; }
    }
    if (hits == 1) return hit;
    if (hits > 1) return 0;
    ns = 0;
    ti_collect(dyn, whole, src, srcs, &ns, 16, 0);                     /* cross-cast: dst must be unambiguous */
    for (int k = 0; k < ns; k++) if (srcs[k] == sub) return nd == 1 ? dsts[0] : 0;
    return 0;
}
