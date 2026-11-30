/* Table of loaded images and their .eh_frame_hdr (FDE / LSDA lookup).
 * Split out of the old nncxxrt.c; see docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

typedef struct { uint64_t base, size, hdr, table; uint32_t count; } EhImage;
#define EH_IMAGES 256
static EhImage g_eh_image[EH_IMAGES];
static SRWLOCK g_eh_image_lock = SRWLOCK_INIT;

uint64_t rd_uleb(uint64_t *p) { uint64_t r = 0; int s = 0; for (;;) { uint8_t b = rd8((*p)++); r |= (uint64_t)(b & 0x7f) << s; s += 7; if (!(b & 0x80)) return r; } }
int64_t rd_sleb(uint64_t *p) {
    uint64_t r = 0; int s = 0;
    for (;;) { uint8_t b = rd8((*p)++); r |= (uint64_t)(b & 0x7f) << s; s += 7; if (!(b & 0x80)) { if ((b & 0x40) && s < 64) r |= ~0ull << s; return (int64_t)r; } }
}
/* DW_EH_PE encoded value at *p (guest memory, already relocated). A stored zero means "none". */
uint64_t rd_enc(uint64_t *p, int enc, uint64_t datarel) {
    uint64_t at = *p, v;
    if (enc == 0xff) return 0;
    switch (enc & 0x0f) {
    case 0x00: case 0x04: case 0x0c: v = rd64(at); *p += 8; break;
    case 0x01: v = rd_uleb(p); break;
    case 0x09: v = (uint64_t)rd_sleb(p); break;
    case 0x02: v = rd16(at); *p += 2; break;
    case 0x0a: v = (uint64_t)(int64_t)(int16_t)rd16(at); *p += 2; break;
    case 0x03: v = rd32(at); *p += 4; break;
    case 0x0b: v = (uint64_t)(int64_t)(int32_t)rd32(at); *p += 4; break;
    default: return 0;
    }
    if (!v) return 0;
    if ((enc & 0x70) == 0x10) v += at;
    else if ((enc & 0x70) == 0x30) v += datarel;
    if (enc & 0x80) v = cxxrt_readable(v, 8) ? rd64(v) : 0;
    return v;
}
int eh_register_image(uint64_t base, uint64_t size, uint64_t hdr) {
    if (!hdr) {
        if (!cxxrt_readable(base, 16)) return 0;
        uint64_t mod0 = base + rd32(base + 4);
        if (!cxxrt_readable(mod0, 0x18) || rd32(mod0) != 0x30444f4d) return 0;       /* "MOD0" */
        hdr = mod0 + (uint64_t)(int64_t)(int32_t)rd32(mod0 + 0x10);
    }
    if (!cxxrt_readable(hdr, 12) || rd8(hdr) != 1 || rd8(hdr + 3) != 0x3b) return 0;      /* version 1, table of datarel sdata4 pairs */
    uint64_t p = hdr + 4;
    (void)rd_enc(&p, rd8(hdr + 1), hdr);                                              /* .eh_frame itself: not needed */
    uint64_t count = rd_enc(&p, rd8(hdr + 2), hdr);
    if (!count) return 0;
    AcquireSRWLockExclusive(&g_eh_image_lock);
    int slot = -1;
    for (int i = 0; i < EH_IMAGES; i++) {
        if (g_eh_image[i].base == base && g_eh_image[i].size) { slot = i; break; }
        if (slot < 0 && !g_eh_image[i].size) slot = i;
    }
    if (slot >= 0) { EhImage im = {base, size, hdr, p, (uint32_t)count}; g_eh_image[slot] = im; }
    ReleaseSRWLockExclusive(&g_eh_image_lock);
    return slot >= 0;
}
/* Resume entries of main: only a game DLL lifted with resume entries exports game_eh_bind. */
typedef struct { uint64_t lp; void (*fn)(Ctx *, uint64_t); } MainResume;
static const MainResume *g_main_resume;
static int g_main_resume_n;
void nro_catch_call(Ctx *c, void (*body)(Ctx *, uint64_t));
void eh_bind_main(void) {
    HMODULE dll = NULL;
    typedef void (*BindFn)(void (*)(Ctx *, void (*)(Ctx *, uint64_t)), const MainResume **, int *);
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&fn_table[0], &dll)) return;
    BindFn bind = (BindFn)(void *)GetProcAddress(dll, "game_eh_bind");
    if (bind) bind(nro_catch_call, &g_main_resume, &g_main_resume_n);
    trace_printf("nncxxrt: main %s\n", bind ? "has landing-pad resume entries" : "was lifted without resume entries (exceptions cannot be handled in main code)");
}
EhResumeFn eh_main_resume_entry(uint64_t lp) {
    int lo = 0, hi = g_main_resume_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_main_resume[mid].lp == lp) return g_main_resume[mid].fn;
        if (g_main_resume[mid].lp < lp) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}
void eh_unregister_image(uint64_t base) {
    AcquireSRWLockExclusive(&g_eh_image_lock);
    for (int i = 0; i < EH_IMAGES; i++) if (g_eh_image[i].base == base) memset(&g_eh_image[i], 0, sizeof g_eh_image[i]);
    ReleaseSRWLockExclusive(&g_eh_image_lock);
}
int eh_find_function(uint64_t pc, EhFunction *out) {
    EhImage im = {0};
    memset(out, 0, sizeof *out);
    AcquireSRWLockShared(&g_eh_image_lock);
    for (int i = 0; i < EH_IMAGES; i++)
        if (g_eh_image[i].size && pc >= g_eh_image[i].base && pc - g_eh_image[i].base < g_eh_image[i].size) { im = g_eh_image[i]; break; }
    ReleaseSRWLockShared(&g_eh_image_lock);
    if (!im.size) return 0;
    /* binary search table: { s32 initial location, s32 FDE address }, both relative to the header, sorted */
    int64_t rel = (int64_t)(pc - im.hdr);
    uint32_t lo = 0, hi = im.count;
    while (hi - lo > 1) { uint32_t mid = lo + (hi - lo) / 2; if ((int32_t)rd32(im.table + 8ull * mid) <= rel) lo = mid; else hi = mid; }
    if ((int32_t)rd32(im.table + 8ull * lo) > rel) return 0;
    uint64_t fde = im.hdr + (uint64_t)(int64_t)(int32_t)rd32(im.table + 8ull * lo + 4);
    uint64_t cie = fde + 4 - rd32(fde + 4);
    /* CIE: length, id, version, augmentation string, code/data alignment, return register, augmentation data */
    int lsda_enc = 0xff, fde_enc = 0, has_z = 0;
    uint64_t p = cie + 8;
    int version = rd8(p++);
    uint64_t aug = p;
    while (rd8(p)) p++;
    p++;
    (void)rd_uleb(&p); (void)rd_sleb(&p);
    if (version == 1) p++; else (void)rd_uleb(&p);
    if (rd8(aug) == 'z') {
        has_z = 1;
        (void)rd_uleb(&p);
        for (uint64_t a = aug + 1; rd8(a); a++) {
            if (rd8(a) == 'L') lsda_enc = rd8(p++);
            else if (rd8(a) == 'R') fde_enc = rd8(p++);
            else if (rd8(a) == 'P') { int e = rd8(p++); (void)rd_enc(&p, e & 0x7f, 0); }
        }
    }
    p = fde + 8;
    uint64_t start = rd_enc(&p, fde_enc, im.hdr), range = rd_enc(&p, fde_enc & 0x0f, 0);
    if (pc < start || pc - start >= range) return 0;
    out->image_base = im.base; out->start = start; out->end = start + range; out->fde = fde;
    if (has_z) { (void)rd_uleb(&p); if (lsda_enc != 0xff) out->lsda = rd_enc(&p, lsda_enc, im.hdr); }
    return 1;
}
