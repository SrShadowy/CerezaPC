/*
 * CerezaPC Vulkan Engine — Compute Buffer Synchronization & Aging
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

static void cb_kept_land(CB *c, int cause) {
    LONG64 t0 = tk();
    if (g_ngcp) gcp_src_changes(c);
    cb_kept_ready(c);
    if (drawlog_on()) printf("DLG f%lld kept_land cause %d CB %llx+%llx stale %d\n", nvn_front_frame_next(), cause, (unsigned long long)c->addr, (unsigned long long)c->size, c->stale);
    cg_unguard((int)(c - g_cb));
    cb_keep_back(c, NULL);
    c->state = 0; c->stale = c->dirty = 0; c->busy = c->touch ? R.serial + 2 : c->kserial; c->touch = 0;      /* touch: a draw of this batch names the buffer (buf_ref): it may be in the command buffer after the one being recorded */
    g_ck_land[cause]++;
    if (--g_cb_nkept == 0) { g_kept_lo = ~0ull; g_kept_hi = 0; }
    R.gen++;                                       /* guest memory changed */
    { LONG64 dt = tk() - t0; g_tm[1] += dt; g_ck_land_tk += dt; if (dt > g_ck_land_max) g_ck_land_max = dt; }
}
/* Round 16, WT_VK_CBASYNC (default 1; 0 = every landing reads the buffer itself): a kept buffer that was not dispatched
 * into for two batches lands WITHOUT the CPU reading device memory (write-combined: 19-20 ms for the largest buffer,
 * runs p16t_bf_d / ica_d): the GPU copies it into a buffer in ordinary host memory (state 4, "landing"), and when that
 * submission has finished the bytes are merged into guest memory from there. Until then the entry counts as kept: a
 * read of an overlapping range, a new compute buffer over it or a guest-memory command first makes the copy finish
 * (submit if it is still being recorded, wait) and lands it: what guest memory holds when anything looks is the same. */
static int g_cb_async = -1;
static LONG64 g_ck_async, g_ck_async_forced, g_ck_dropped, g_ck_drawn;
static uint32_t g_cb_batch = 1;                    /* counts batches (vk_submit) */
static void cb_land_start(CB *c) {
    if (c->stg_cap < c->size) {
        if (c->stg) { vkDestroyBuffer(V.device, c->stg, NULL); vmem_free(c->stg_mem); c->stg = NULL; }      /* only ever named by a landing that has finished */
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        VkMemoryRequirements rq;
        c->stg_cap = (c->size + 4095) & ~(uint64_t)4095;
        bi.size = c->stg_cap; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VKC(vkCreateBuffer(V.device, &bi, NULL, &c->stg));
        vkGetBufferMemoryRequirements(V.device, c->stg, &rq);
        VkFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        int found = 0;
        for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++) if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & want) == want) found = 1;
        if (!found) want &= ~(VkFlags)VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        c->stg_mem = vmem_alloc(rq, want, 2);
        VKC(vkBindBufferMemory(V.device, c->stg, c->stg_mem.mem, c->stg_mem.off));
    }
    pass_end(); cmd_begin();
    VkBufferCopy r = {0, 0, c->size};
    vkCmdCopyBuffer(R.cmd, c->buf, c->stg, 1, &r);
    c->state = 4; c->lserial = R.serial + 1;       /* the number the command buffer being recorded gets at its submission */
    g_ck_async++;
}
static void cb_land_finish(CB *c) {                /* state 4 and its copy has finished */
    if (g_ngcp) gcp_src_changes(c);
    LONG64 t0 = tk();
    cg_unguard((int)(c - g_cb));
    cb_keep_back(c, (const uint8_t *)c->stg_mem.map);
    c->state = 0; c->stale = c->dirty = 0; c->busy = c->lserial > c->kserial ? c->lserial : c->kserial;
    if (--g_cb_nkept == 0) { g_kept_lo = ~0ull; g_kept_hi = 0; }
    R.gen++;
    { LONG64 dt = tk() - t0; g_tm[1] += dt; g_ck_land_tk += dt; if (dt > g_ck_land_max) g_ck_land_max = dt; }
}
static void cb_land_force(CB *c, int cause) {      /* the bytes are needed in guest memory now */
    if (drawlog_on()) printf("DLG f%lld land_force cause %d CB %llx+%llx%s\n", nvn_front_frame_next(), cause, (unsigned long long)c->addr, (unsigned long long)c->size, R.done < c->lserial ? " WAIT" : "");
    if (R.recording && c->lserial > R.serial) cmd_submit(NULL, NULL);
    if (R.done < c->lserial) {
        for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= c->lserial) slot_wait(&R.slot[i]);
        if (R.done < c->lserial) R.done = c->lserial;
    }
    g_ck_async_forced++; g_ck_land[cause]++;
    cb_land_finish(c);
}
static void cb_landing_poll(void) {                /* at the start of a batch: landings whose copy has finished; never waits */
    int open = 0;
    for (int i = 0; i < CB_N; i++) if (g_cb[i].state == 4 && R.done < g_cb[i].lserial) open = 1;
    if (open) for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && vkGetFenceStatus(V.device, R.slot[i].fence) == VK_SUCCESS) slot_wait(&R.slot[i]);
    for (int i = 0; i < CB_N; i++) if (g_cb[i].state == 4 && R.done >= g_cb[i].lserial) cb_land_finish(&g_cb[i]);
}
/* The kept and landing buffers as they are at the START of the batch (cb_kept_index, from vk_submit): during a batch the
 * set only shrinks (a buffer becomes kept only when a batch has finished), so a walk over this list sees every one. With
 * a landing in flight the count stays above zero for the whole batch, and every range a draw names was compared with
 * all 256 entries (runs p16_e_bfe / p16t_bf_g: draw preparation 4.1 -> 5.5-6.5 ms); now with the few of the list, inside
 * bounds that are exact at the start of the batch. */
static int16_t g_kept_idx[CB_N];
static int g_kept_n;
static uint64_t g_kept_key[CB_N], g_kept_max;      /* #156: sorted by address, as the live list (cb_live_from); the largest size in it */
static int cb_kept_cmp(const void *a, const void *b);
static int cb_kept_from(uint64_t addr, uint64_t size) {      /* the first entry that can hold or overlap a range starting at addr; walk while g_kept_key[n] < addr + size */
    uint64_t from = addr > g_kept_max ? addr - g_kept_max : 0;
    int lo = 0, hi = g_kept_n;
    (void)size;
    while (lo < hi) { int m = (lo + hi) / 2; if (g_kept_key[m] < from) lo = m + 1; else hi = m; }
    return lo;
}
/* #45: the pages of the buffers buf_ref walks, hashed: a page with no bit is in none of them. Most ranges a draw names
 * touch no compute buffer, and the walks cost 16 ms a frame on the chapter 3 ride (20,000 ranges, 170 kept buffers). A
 * bit that is no longer true only costs the walk. */
#define CB_PF_BITS (1u << 18)
static uint64_t g_cb_pf[CB_PF_BITS / 64];
static void cb_pf_set(uint64_t addr, uint64_t size) {
    if (!size) return;
    for (uint64_t p = addr >> 12, e = (addr + size - 1) >> 12; p <= e; p++) { unsigned h = (unsigned)(p * 2654435761u) >> 14; g_cb_pf[h >> 6] |= 1ull << (h & 63); }
}
static int cb_pf_any(uint64_t addr, uint64_t size) {
    uint64_t p = addr >> 12, e = (addr + size - 1) >> 12;
    if (!size || e - p > 16) return 1;
    for (; p <= e; p++) { unsigned h = (unsigned)(p * 2654435761u) >> 14; if (g_cb_pf[h >> 6] >> (h & 63) & 1) return 1; }
    return 0;
}
/* #156: every walk asks the filter, not only buf_ref's: the demon rides have 600 live buffers, and the walks of the vertex
 * streams' and indirect draws' ranges were half of the render thread (15 of its 27 ms at 2,400 draws). 1 = no live or kept
 * buffer has a page of the range. WT_VK_CBPF: 0 off, 2 test: nothing is skipped and a walk's hit the filter denies is reported. */
static int g_cb_pf_mode = -1;
static int cb_pf_skip(uint64_t addr, uint64_t size) {
    if (g_cb_pf_mode < 0) { const char *e = getenv("WT_VK_CBPF"); g_cb_pf_mode = e ? atoi(e) : 1; }
    return g_cb_pf_mode == 1 && !cb_pf_any(addr, size);
}
static void cb_pf_hit(uint64_t addr, uint64_t size, const char *who) {      /* a walk found a buffer */
    static int said;
    if (g_cb_pf_mode == 2 && !cb_pf_any(addr, size) && !said++) printf("nvn_vk_cbpf: FAILED: %s: range %llx +%llx is in a buffer the filter denies\n", who, (unsigned long long)addr, (unsigned long long)size);
}
static void cb_kept_index(void) {
    g_kept_n = 0; g_kept_lo = ~0ull; g_kept_hi = 0; g_kept_max = 0;
    memset(g_cb_pf, 0, sizeof g_cb_pf);
    for (int n = 0; n < g_live_n; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1) cb_pf_set(c->addr, c->size); }
    if (!g_cb_nkept) return;
    for (int i = 0; i < CB_N; i++) {
        if (g_cb[i].state < 3) continue;
        cb_pf_set(g_cb[i].addr, g_cb[i].size);
        g_kept_idx[g_kept_n++] = (int16_t)i;
        if (g_cb[i].addr < g_kept_lo) g_kept_lo = g_cb[i].addr;
        if (g_cb[i].addr + g_cb[i].size > g_kept_hi) g_kept_hi = g_cb[i].addr + g_cb[i].size;
        if (g_cb[i].size > g_kept_max) g_kept_max = g_cb[i].size;
    }
    qsort(g_kept_idx, (size_t)g_kept_n, sizeof g_kept_idx[0], cb_kept_cmp);
    for (int n = 0; n < g_kept_n; n++) g_kept_key[n] = g_cb[g_kept_idx[n]].addr;
}
static int cb_kept_cmp(const void *a, const void *b) {
    uint64_t x = g_cb[*(const int16_t *)a].addr, y = g_cb[*(const int16_t *)b].addr;
    return x < y ? -1 : x > y;
}
/* [witchtime] issues 132, 133: a guest-memory command overwrites every byte of a kept (or landing) buffer: what compute left
 * there is never read again, so the entry is dropped instead of landed. B3 clears its culling counts at the start of each frame
 * that way; landing them first made the frame wait for the GPU. WT_VK_CBDISCARD=0: off. */
static int g_cb_discard = -1;
static void cb_kept_discard(uint64_t addr, uint64_t size) {
    if (g_cb_discard < 0) g_cb_discard = !(getenv("WT_VK_CBDISCARD") && !atoi(getenv("WT_VK_CBDISCARD")));
    if (!g_cb_discard || !g_cb_nkept || addr >= g_kept_hi || addr + size <= g_kept_lo) return;
    for (int n = 0; n < g_kept_n && g_cb_nkept; n++) {      /* the kept and landing buffers as at the batch start (the set only shrinks) */
        int i = g_kept_idx[n];
        CB *c = &g_cb[i];
        if (c->state < 3 || c->addr < addr || c->addr + c->size > addr + size) continue;
        if (g_ngcp) gcp_src_changes(c);
        uint64_t busy = c->touch ? R.serial + 2 : c->kserial;      /* touch: a draw of this batch names it; a landing's copy (state 4) still reads it */
        if (c->state == 4 && c->lserial > busy) busy = c->lserial;
        cg_unguard(i);
        c->state = 0; c->stale = c->dirty = 0; c->touch = 0; c->busy = busy; g_ck_discarded++;
        if (--g_cb_nkept == 0) { g_kept_lo = ~0ull; g_kept_hi = 0; }
    }
}
static void cb_kept_range(uint64_t addr, uint64_t size, int cause) {
    if (!g_cb_nkept || addr >= g_kept_hi || addr + size <= g_kept_lo || cb_pf_skip(addr, size)) return;
    for (int n = cb_kept_from(addr, size); n < g_kept_n && g_kept_key[n] < addr + size && g_cb_nkept; n++) {
        int i = g_kept_idx[n];
        if (g_cb[i].state < 3 || !(addr < g_cb[i].addr + g_cb[i].size && g_cb[i].addr < addr + size)) continue;
        cb_pf_hit(addr, size, "cb_kept_range");
        if (g_cb[i].state == 3) cb_kept_land(&g_cb[i], cause); else cb_land_force(&g_cb[i], cause);
    }
}
/* WT_VK_CBKEEP, the write check (WT_VK_CBWW=0: off). The whole pages inside the range are asked of the write watch
 * (a stamp newer than the one of the fill = the CPU wrote one of them); the bytes of the range on its first and last,
 * shared, page are compared with the snapshot of the fill (guest memory there is untouched by us since the fill). */
static int g_cb_ww = -1;
static uint64_t cb_ww_query(CB *k) {
    uintptr_t a = (uintptr_t)k->addr, e = a + (uintptr_t)k->size, lo = (a + 4095) & ~(uintptr_t)4095, hi = e & ~(uintptr_t)4095;
    if (g_cb_merge <= 0) return nvn_front_mem_newest((void *)a, (size_t)k->size);
    return hi > lo ? nvn_front_mem_newest((void *)lo, hi - lo) : 1;
}
static int cb_guest_wrote(CB *k) {
    uintptr_t a = (uintptr_t)k->addr, e = a + (uintptr_t)k->size, lo = (a + 4095) & ~(uintptr_t)4095, hi = e & ~(uintptr_t)4095;
    if (k->snap) {
        if (hi <= lo) return memcmp((void *)a, k->snap, (size_t)k->size) != 0;
        if (lo > a && memcmp((void *)a, k->snap, lo - a)) return 1;
        if (e > hi && memcmp((void *)hi, k->snap + (hi - a), e - hi)) return 1;
    }
    uint64_t nw = cb_ww_query(k);
    if (!nw) { g_ck_unwatched++; return 0; }
    return nw > k->ww;
}
static int cb_kept_wrote(CB *k) {                  /* [witchtime] asked once per batch, as buf_ref and indirect_src ask */
    if (k->wchk != g_cb_batch) { k->wchk = g_cb_batch; k->wrote = (uint8_t)(g_cb_ww > 0 && cb_guest_wrote(k)); }
    return k->wrote;
}
static void cb_kept_all(int cause) { for (int i = 0; i < CB_N && g_cb_nkept; i++) { if (g_cb[i].state == 3) cb_kept_land(&g_cb[i], cause); else if (g_cb[i].state == 4) cb_land_force(&g_cb[i], cause); } }
static void cb_kept_age(void) {                    /* at the start of a batch */
    static int lim = -1;
    if (lim < 0) lim = getenv("WT_VK_CBAGE") && atoi(getenv("WT_VK_CBAGE")) > 0 ? atoi(getenv("WT_VK_CBAGE")) : 2;      /* batches a kept buffer may stay without a dispatch into it */
    if (g_cb_async < 0) g_cb_async = !(getenv("WT_VK_CBASYNC") && !atoi(getenv("WT_VK_CBASYNC")));
    cb_landing_poll();
    oq_poll();                                     /* [Recomps#1] */
    for (int i = 0; i < CB_N && g_cb_nkept; i++) {
        CB *c = &g_cb[i];
        if (c->state == 3 && c->touch) { c->touch = 0; c->age = 0; c->kserial = R.serial + 1; continue; }      /* drawn from in the last batch: every command of that batch is in a submission up to this number */
        if (c->state != 3 || ++c->age <= lim) continue;
        if (!c->stale) {                           /* compute never wrote it: guest memory holds the same bytes: nothing to copy */
            cg_unguard(i);
            c->state = 0; c->dirty = 0; c->busy = c->kserial; g_ck_dropped++;
            if (--g_cb_nkept == 0) { g_kept_lo = ~0ull; g_kept_hi = 0; }
        } else if (g_cb_async) { g_ck_land[0]++; cb_land_start(c); }
        else cb_kept_land(c, 0);
    }
}
/* [Recomps#1] counter reports of finished command buffers land now (the GPU has written them); never waits */
static void oq_poll(void) {
    int any = 0;
    for (int i = 0; i < NSLOT; i++) if ((g_oq_nev[i] || g_lr_nev[i]) && R.slot[i].pending) any = 1;      /* finding 118: texel read-backs too */
    if (any) for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && vkGetFenceStatus(V.device, R.slot[i].fence) == VK_SUCCESS) slot_wait(&R.slot[i]);
}
static void cb_poll(void) {                        /* pending CBs whose submission has finished are copied back; never waits */
    oq_poll();
    if (g_cb_pending) {
        if (R.done < g_cb_serial) for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && vkGetFenceStatus(V.device, R.slot[i].fence) == VK_SUCCESS) slot_wait(&R.slot[i]);
        if (R.done >= g_cb_serial) cb_land(0);
    }
    gcp_settle_done();                             /* [witchtime] also with nothing pending: a fence wait that waited (vk_sync_wait) answers with the GPU copies settled */
}
/* [Recomps#1] the host clock in ns, the timestamp nvn_gl.c's now_ns() writes for counter reports */
static uint64_t vk_now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / f.QuadPart) * 1000000000ull + (uint64_t)(t.QuadPart % f.QuadPart) * 1000000000ull / (uint64_t)f.QuadPart;
}
static void cb_sync(void) {                        /* guest memory must hold what compute wrote, now */
    int mid = g_cb_live != 0;
    if (!g_cb_live && !g_cb_pending) return;
    if (g_cb_live) { g_cb_serial = cmd_submit(NULL, NULL); R.cb_syncs++; }
    if (R.done < g_cb_serial) {
        LARGE_INTEGER t0, t1;
        if (drawlog_on()) printf("DLG f%lld cb_sync WAIT for %llu (done %llu, live %d, pending %d) from %p\n", nvn_front_frame_next(), (unsigned long long)g_cb_serial, (unsigned long long)R.done, g_cb_live, g_cb_pending, __builtin_return_address(0));
        QueryPerformanceCounter(&t0);
        for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= g_cb_serial) slot_wait(&R.slot[i]);
        if (R.done < g_cb_serial) R.done = g_cb_serial;
        QueryPerformanceCounter(&t1);
        R.cb_waits++; R.cb_wait_ticks += t1.QuadPart - t0.QuadPart;
    }
    cb_land(mid);
}
