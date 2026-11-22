/*
 * CerezaPC Vulkan Engine — Compute Buffer References & Indirect Tracking
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

/* [witchtime] the entries made live (state 1) in this batch, in order; an entry that left state 1 since is skipped where the list
 * is read. buf_ref asks cb_inside / cb_overlap for about 15,000 ranges a frame in Tokyo, and the walk up to g_cb_hi (several
 * hundred entries once the table holds kept buffers) was the largest part of buf_ref; live entries are a few dozen. Live
 * entries do not overlap (cb_new lands an overlapping one first), so the order does not change what is found. */
/* #156: the first place in the list whose key is addr or more. A buffer that holds or overlaps [addr, addr + size) starts
 * above addr - g_live_max and below addr + size: the walks look only there (the rides have 600 live buffers, and a walk
 * of them all for each range that passes the page filter was a fifth of the render thread). An entry whose slot was
 * taken again keeps its old key; the walks test the buffer's own fields, as before, so it can only cost a compare. */
static int cb_live_from(uint64_t addr) {
    int lo = 0, hi = g_live_n;
    while (lo < hi) { int m = (lo + hi) / 2; if (g_live_key[m] < addr) lo = m + 1; else hi = m; }
    return lo;
}
static void cb_live_add(CB *c) {
    if (g_live_n == CB_N) {                        /* full of entries that left state 1: keep the live ones */
        int n = 0;
        for (int i = 0; i < g_live_n; i++) if (g_cb[g_live_idx[i]].state == 1) { g_live_idx[n] = g_live_idx[i]; g_live_key[n++] = g_live_key[i]; }
        g_live_n = n;
    }
    if (!g_live_n) g_live_max = 0;
    int at = cb_live_from(c->addr);
    memmove(&g_live_idx[at + 1], &g_live_idx[at], (size_t)(g_live_n - at) * sizeof g_live_idx[0]);
    memmove(&g_live_key[at + 1], &g_live_key[at], (size_t)(g_live_n - at) * sizeof g_live_key[0]);
    g_live_idx[at] = (int)(c - g_cb); g_live_key[at] = c->addr; g_live_n++;
    if (c->size > g_live_max) g_live_max = c->size;
    cb_pf_set(c->addr, c->size);
}
static void cb_batch_end(void) {
    if (!g_cb_live) return;
    g_cb_serial = cmd_submit(NULL, NULL);
    for (int n = 0; n < g_live_n; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1) { c->state = 2; c->kserial = g_cb_serial; c->touch = 0; if (!c->wserial || c->wserial > g_cb_serial) c->wserial = g_cb_serial; } }
    g_live_n = 0;
    g_cb_pending = g_cb_live; g_cb_live = 0; g_live_lo = ~0ull; g_live_hi = 0;
}
/* g_cb_hi = one past the highest entry cb_new has ever handed out (it never goes down): the walks for kept buffers stop
 * there. The searches for live ones read g_live_idx (above). */
static int g_cb_hi, g_cb_bound = -1;
static CB *cb_inside(uint64_t addr, uint64_t size) {
    static CB *last;                               /* #156: the indirect draws of a pass read their counts from one buffer */
    int hit = last && last->state == 1 && addr >= last->addr && addr + size <= last->addr + last->size;
    if (hit && g_cb_pf_mode != 2) return last;
    if (cb_pf_skip(addr, size)) return NULL;
    for (int n = cb_live_from(addr > g_live_max ? addr - g_live_max : 0); n < g_live_n && g_live_key[n] < addr + size; n++) {
        CB *c = &g_cb[g_live_idx[n]];
        if (c->state != 1 || addr < c->addr || addr + size > c->addr + c->size) continue;
        cb_pf_hit(addr, size, "cb_inside");
        if (hit && c != last) { static int said; if (!said++) printf("nvn_vk_cbpf: FAILED: cb_inside: range %llx +%llx is in two live buffers\n", (unsigned long long)addr, (unsigned long long)size); }
        return last = c;
    }
    return NULL;
}
static void cb_live_check(uint64_t addr, uint64_t size, int found, const char *who) {      /* WT_VK_CBPF=2 (test): the walk of the whole list finds the same */
    static int said;
    int all = 0;
    for (int n = 0; n < g_live_n; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1 && addr < c->addr + c->size && c->addr < addr + size) all = 1; }
    if (all != found && !said++) printf("nvn_vk_cbpf: FAILED: %s: range %llx +%llx: the sorted walk says %d, the whole list %d\n", who, (unsigned long long)addr, (unsigned long long)size, found, all);
}
static int cb_overlap(uint64_t addr, uint64_t size) {
    if (g_cb_pf_mode == 2) { int f = 0; for (int n = cb_live_from(addr > g_live_max ? addr - g_live_max : 0); n < g_live_n && g_live_key[n] < addr + size; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1 && addr < c->addr + c->size && c->addr < addr + size) f = 1; } cb_live_check(addr, size, f, "cb_overlap"); }
    if (cb_pf_skip(addr, size)) return 0;
    for (int n = cb_live_from(addr > g_live_max ? addr - g_live_max : 0); n < g_live_n && g_live_key[n] < addr + size; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1 && addr < c->addr + c->size && c->addr < addr + size) { cb_pf_hit(addr, size, "cb_overlap"); return 1; } }
    return 0;
}
/* [witchtime] 1 = the range overlaps a compute buffer of this batch (state 1) or one the GPU may still write from the batch
 * before (state 2): guest memory there is not what compute made yet (cb_sync). Kept buffers (state 3, 4): cb_kept_range. */
static int cb_sync_needed(uint64_t addr, uint64_t size) {
    if (g_cb_live && cb_overlap(addr, size)) return 1;
    if (g_cb_pending)
        for (int i = 0; i < g_cb_hi; i++) if (g_cb[i].state == 2 && addr < g_cb[i].addr + g_cb[i].size && g_cb[i].addr < addr + size) return 1;
    return 0;
}
/* [witchtime] guest memory the CPU is about to read (indirect draw / dispatch records) holds what compute wrote into it */
static void cpu_read_sync(uint64_t addr, uint64_t size) {
    if (g_ngcp) gcp_touch(addr, size);
    if (g_cb_live && cb_overlap(addr, size)) cb_sync();
    if (g_cb_nkept) cb_kept_range(addr, size, 3);
}
/* [witchtime] Where the CPU reads indirect draw / dispatch records. GPU-driven culling writes them with compute: a CB of this
 * batch that holds the whole range is read through its mapping once the GPU has run what is recorded so far (submit + wait:
 * about 0.3 ms), a kept CB through its mapping as it is; neither lands (landing every CB and streaming every range again
 * afterwards cost 515 ms a frame in chapter 1). Anything else: from guest memory once compute output there has landed. */
static uint64_t g_gpu_writes, g_gpu_writes_seen;   /* [witchtime] dispatches / storing draws recorded; the count at the last wait of indirect_src */
static const uint8_t *indirect_src(uint64_t addr, uint64_t size) {
    CB *c = g_cb_live ? cb_inside(addr, size) : NULL;
    if (c && c->mem.map && g_gpu_writes == g_gpu_writes_seen) { if (drawlog_on()) printf("DLI f%lld src %llx+%llx live CB %llx+%llx, no wait\n", nvn_front_frame_next(), (unsigned long long)addr, (unsigned long long)size, (unsigned long long)c->addr, (unsigned long long)c->size); return (const uint8_t *)c->mem.map + (addr - c->addr); }      /* nothing written since the last wait */
    if (c && c->mem.map) {
        if (drawlog_on()) printf("DLI f%lld src %llx+%llx live CB %llx+%llx, WAIT (serial %llu, done %llu)\n", nvn_front_frame_next(), (unsigned long long)addr, (unsigned long long)size, (unsigned long long)c->addr, (unsigned long long)c->size, (unsigned long long)R.serial, (unsigned long long)R.done);
        if (R.recording) {                         /* the shader writes are made visible to the host before the wait */
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            pass_end();
            mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(R.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        }
        uint64_t sr = cmd_submit(NULL, NULL);
        for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= sr) slot_wait(&R.slot[i]);
        if (R.done < sr) R.done = sr;
        R.cb_waits++; g_gpu_writes_seen = g_gpu_writes;
        return (const uint8_t *)c->mem.map + (addr - c->addr);
    }
    if (!c && g_cb_nkept && addr < g_kept_hi && addr + size > g_kept_lo && !cb_pf_skip(addr, size))
        for (int n = cb_kept_from(addr, size); n < g_kept_n && g_kept_key[n] < addr + size; n++) {
            CB *k = &g_cb[g_kept_idx[n]];
            if (k->state != 3 || addr < k->addr || addr + size > k->addr + k->size || !k->mem.map) continue;
            if (k->wchk != g_cb_batch) { k->wchk = g_cb_batch; k->wrote = (uint8_t)(g_cb_ww > 0 && cb_guest_wrote(k)); }
            if (k->wrote) break;
            if (drawlog_on()) printf("DLI f%lld src %llx+%llx kept CB %llx+%llx\n", nvn_front_frame_next(), (unsigned long long)addr, (unsigned long long)size, (unsigned long long)k->addr, (unsigned long long)k->size);
            cb_kept_ready(k);
            return (const uint8_t *)k->mem.map + (addr - k->addr);
        }
    if (drawlog_on()) printf("DLI f%lld src %llx+%llx guest memory%s\n", nvn_front_frame_next(), (unsigned long long)addr, (unsigned long long)size, g_cb_live && cb_overlap(addr, size) ? " (overlaps a live CB: cb_sync)" : "");
    cpu_read_sync(addr, size);
    return P(addr);
}
/* [witchtime] issues 132, 133: B3 culls on the GPU. Each object is an indirect draw of at most one record kept in guest memory,
 * and a compute dispatch of the same batch writes its count (0 or 1) into a buffer the CPU cleared at the start of the frame.
 * Reading that count on the CPU (indirect_src) made the render thread wait for everything the GPU had queued, the previous
 * frame included: the replay and the GPU took turns. Now such a draw goes to the GPU whole: the records are copied into the
 * ring (the CPU knows them) and vkCmdDraw(Indexed)IndirectCount reads the count from the compute buffer itself; a culled
 * object costs its draw preparation instead of a wait. Records compute wrote stay on the CPU path. WT_VK_GPUCOUNT=0: off. */
#define GPUCOUNT_DEFAULT 1
static int g_gpucount = -1;
static int gce_init(void); static int gce_room(CB *pc, unsigned n); static int gce_add(CB *pc, uint64_t param, uint64_t roff, unsigned n, unsigned sz);
static LONG64 g_gc_calls, g_gc_draws, g_gc_fallback, g_gr_calls, g_gr_noext;
static int gpucount_on(void) {
    if (g_gpucount < 0) {
        const char *e = getenv("WT_VK_GPUCOUNT");
        int want = e ? atoi(e) : GPUCOUNT_DEFAULT;
        g_gpucount = want == 1 && vkCmdDrawIndexedIndirectCount_ && vkCmdDrawIndirectCount_ && D.f2.features.drawIndirectFirstInstance;
        if (want && !g_gpucount && D.f2.features.drawIndirectFirstInstance && gce_init()) g_gpucount = 2;      /* no drawIndirectCount (MoltenVK), or WT_VK_GPUCOUNT=2 */
        printf("nvn_vk: indirect draws whose count or records compute wrote: %s\n", g_gpucount == 2 ? "records read by the GPU (vkCmdDraw(Indexed)Indirect), a count applied by a compute pass before the command buffer (no drawIndirectCount, or WT_VK_GPUCOUNT=2)" : g_gpucount ? "read by the GPU (vkCmdDraw(Indexed)Indirect(Count))" : !want ? "read on the CPU (WT_VK_GPUCOUNT=0)" : "read on the CPU (the device lacks drawIndirectCount and what its stand-in needs: drawIndirectFirstInstance, VK_KHR_push_descriptor)");
    }
    return g_gpucount;
}
static int gpu_written(uint64_t addr, uint64_t size) {       /* a CB of this batch holds the range and the CPU would wait to read it */
    if (!gpucount_on() || !g_cb_live || g_gpu_writes == g_gpu_writes_seen) return 0;
    CB *c = cb_inside(addr, size);
    return c && !((addr - c->addr) & 3);           /* Vulkan reads records and counts at offsets that are multiples of 4 */
}
/* [witchtime] issues 120, 156: an indirect draw of up to n > 1 records the game wrote, with a count compute wrote (the title, cutscenes
 * and the demon rides have one a frame): the GPU reads the count as for n == 1, so the render thread no longer waits for the
 * GPU there (that wait put the whole GPU frame inside the replay: frame time = replay + GPU). The records past the count are never
 * drawn but their indices are bound, so each must lie inside the index buffer. WT_VK_GPUCOUNT_MULTI=0: off. */
static const uint8_t *indirect_src(uint64_t addr, uint64_t size); static int index_extent(uint64_t ib, uint64_t *size);
static int recs_bounded(uint64_t recs, unsigned n, unsigned stride, unsigned sz, unsigned elements, uint64_t ib, unsigned t) {
    static int on = -1;
    if (on < 0) on = getenv("WT_VK_GPUCOUNT_MULTI") ? atoi(getenv("WT_VK_GPUCOUNT_MULTI")) : 1;
    if (!on || !D.f2.features.multiDrawIndirect) return 0;      /* a maximum above 1 needs the feature */
    if (!elements) return 1;
    uint64_t ext = 0;
    if (!index_extent(ib, &ext)) return 0;
    const uint8_t *rec = indirect_src(recs, (uint64_t)(n - 1) * stride + sz);
    for (unsigned k = 0; k < n; k++) {
        uint32_t d[5]; memcpy(d, rec + (uint64_t)k * stride, sz);
        if (d[0] && d[1] && (((uint64_t)d[2] + d[0]) << t) > ext) return 0;
    }
    return 1;
}
/* The bound of an index buffer whose indices compute chooses: the NVN buffer the index address is in (nvn_stub.c), from it to
 * the buffer's end. A few addresses a frame; each answer is kept and checked against the buffer object (lock-free). */
int nvn_stub_buffer_of(uint64_t addr, uint64_t *key, uint64_t *base, uint64_t *size); int nvn_stub_buffer_still(uint64_t key, uint64_t base, uint64_t size);
static int index_extent(uint64_t ib, uint64_t *size) {
    static struct { uint64_t ib, key, base, size; } c[16];
    static int next;
    for (int i = 0; i < 16; i++)
        if (c[i].ib == ib && c[i].size && nvn_stub_buffer_still(c[i].key, c[i].base, c[i].size)) { *size = c[i].base + c[i].size - ib; return 1; }
    uint64_t key, base, sz;
    if (!nvn_stub_buffer_of(ib, &key, &base, &sz) || base + sz - ib > R.ring_size / 4) return 0;
    int i = next++ & 15;
    c[i].ib = ib; c[i].key = key; c[i].base = base; c[i].size = sz;
    *size = base + sz - ib;
    return 1;
}
/* [witchtime] TEST ONLY (with WT_VK_DRAWLOG): a storage range of a draw / dispatch and its first words as the GPU will see them */
static void drawlog_ssbo(const char *who, int k, Range r, int written) {
    CB *c = g_cb_live && r.addr ? cb_inside(r.addr, r.size) : NULL;
    const uint32_t *w = c && c->mem.map ? (const uint32_t *)((const uint8_t *)c->mem.map + (r.addr - c->addr)) : r.addr ? (const uint32_t *)P(r.addr) : NULL;
    printf("  %s s%d %llx+%llx%s%s", who, k, (unsigned long long)r.addr, (unsigned long long)r.size, written ? " W" : "", c ? " (live CB)" : "");
    if (w && r.size >= 16) printf(" = %08x %08x %08x %08x", w[0], w[1], w[2], w[3]);
    printf("\n");
}
static LONG64 g_cb_evicted;                       /* [witchtime] kept buffers landed early for want of a slot */
static CB *cb_new(uint64_t addr, uint64_t size) {
    CB *c = NULL, *empty = NULL, *victim = NULL;
    if (cb_keep_mode() && g_cb_nkept) {            /* WT_VK_CBKEEP: the buffer of the last dispatch into this very range, as the GPU left it */
        for (int i = 0; i < g_cb_hi; i++) {
            CB *k = &g_cb[i];
            if (k->state != 3 || k->addr != addr || k->size != size) continue;
            if (g_cb_ww && cb_guest_wrote(k)) { cb_kept_land(k, 4); break; }      /* the game wrote into the range: merged back, then filled again below */
            if (g_ngcp) gcp_src_rewritten(k);      /* [witchtime] the GPU writes it again: copies from it keep their bytes (issue 156: on the GPU, no wait) */
            k->state = 1; k->dirty = 0; g_cb_live++; g_ck_hits++; cb_live_add(k);
            if (--g_cb_nkept == 0) { g_kept_lo = ~0ull; g_kept_hi = 0; }
            if (addr < g_live_lo) g_live_lo = addr;
            if (addr + size > g_live_hi) g_live_hi = addr + size;
            return k;
        }
        cb_kept_range(addr, size, 2);
    }
    for (int pass = 0; pass < 2 && !c && !empty && !victim; pass++) {
        if (pass) {                                /* [witchtime] every slot holds a kept buffer (a fight of a later chapter: 660 ranges): the least
                                                    * recently used one not named in this batch lands, and its slot is taken once the GPU is past it */
            CB *old = NULL;
            for (int i = 0; i < g_cb_hi; i++) { CB *k = &g_cb[i]; if (k->state == 3 && !k->touch && (!old || k->kserial < old->kserial)) old = k; }
            if (!old) break;
            cb_kept_land(old, 2);
            g_cb_evicted++;
            if (old->busy > R.done) {
                for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= old->busy) slot_wait(&R.slot[i]);
                if (old->busy > R.done) old->busy = R.done;      /* submitted and finished (the slots above), or never submitted */
            }
        }
        for (int i = 0; i < CB_N && !c; i++) {
            CB *k = &g_cb[i];
            if (k->state || k->busy > R.done) continue;
            if (!k->buf) { if (!empty) empty = k; }
            else if (k->cap >= size && k->cap <= size * 2 + 4096) c = k;
            else if (!victim) victim = k;
        }
    }
    if (!c) {
        c = empty ? empty : victim;
        if (!c) vkd_fail("more than 1024 storage buffers written by compute in one batch");
        if (c->buf) { vkDestroyBuffer(V.device, c->buf, NULL); vmem_free(c->mem); c->buf = NULL; }      /* free and not busy: nothing in flight names it */
        if (g_cb_cached < 0) {                     /* read back by the CPU: cached host memory when the device has it */
            g_cb_cached = 0;
            for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++) if ((D.mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) g_cb_cached = 1;
        }
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        VkMemoryRequirements rq;
        c->cap = (size + 4095) & ~(uint64_t)4095;
        bi.size = c->cap; bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VKC(vkCreateBuffer(V.device, &bi, NULL, &c->buf));
        vkGetBufferMemoryRequirements(V.device, c->buf, &rq);
        VkFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | (g_cb_cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0);
        int found = 0;
        for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++) if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & want) == want) found = 1;
        if (!found) want &= ~(VkFlags)VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        /* [witchtime] default 0: B3 reads compute output back on the CPU every frame (about 16 MB), and CPU reads of device-local
         * host-visible memory (BAR) took 300 ms a frame (3 fps in chapter 1); host-cached memory: 4 ms. WT_VK_CBMEM=1: BAR. */
        if (g_cb_dl < 0) g_cb_dl = getenv("WT_VK_CBMEM") ? atoi(getenv("WT_VK_CBMEM")) : 0;
        if (g_cb_dl == 1) {                        /* round 16: where the GPU writes and reads them without the bus (the CPU reads them only at a landing) */
            VkFlags dl = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++)
                if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & dl) == dl && D.mp.memoryHeaps[D.mp.memoryTypes[i].heapIndex].size >= (2ull << 30)) { want = dl; break; }
        }
        c->mem = vmem_alloc(rq, want, want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? 3 : 2);
        VKC(vkBindBufferMemory(V.device, c->buf, c->mem.mem, c->mem.off));
        R.cb_made++;
    }
    c->addr = addr; c->size = size; c->state = 1; c->dirty = 0; cb_live_add(c);
    if (addr < g_live_lo) g_live_lo = addr;
    if (addr + size > g_live_hi) g_live_hi = addr + size;
    if ((int)(c - g_cb) + 1 > g_cb_hi) g_cb_hi = (int)(c - g_cb) + 1;
    if (g_cb_merge < 0) g_cb_merge = !(getenv("WT_VK_CBMERGE") && !atoi(getenv("WT_VK_CBMERGE")));
    if (g_cb_ww < 0) g_cb_ww = !(getenv("WT_VK_CBWW") && !atoi(getenv("WT_VK_CBWW")));
    if (g_ngcp) gcp_touch(addr, size);             /* [witchtime] a GPU copy into the range gets there first */
    if (g_cb_keep > 0 && g_cb_ww) c->ww = cb_ww_query(c);      /* BEFORE the copy: a write between this question and the copy is in the copy and is also seen at the next question (the buffer is then filled once more) */
    if (g_cb_merge) {                              /* the snapshot the copy-back is compared with (cb_land) */
        if (c->snap_cap < size) { free(c->snap); c->snap_cap = (size + 4095) & ~(uint64_t)4095; c->snap = malloc((size_t)c->snap_cap); }
        memcpy(c->snap, P(addr), (size_t)size);
        memcpy(c->mem.map, c->snap, (size_t)size);
    } else
    memcpy(c->mem.map, P(addr), (size_t)size);
    c->stale = 0; g_ck_fills++; g_ck_fill_bytes += (LONG64)size;
    g_cb_live++;
    return c;
}
typedef struct { uint64_t off, size; int zero; VkBuffer buf; } BufRef;
/* Where a command reads the guest range from: a CB of this batch that contains it, else the stream ring. align: the offset
 * alignment the use needs (storage descriptors), 1 = none. Returns 1 when a CB is bound. */
static int buf_ref(uint64_t addr, uint64_t size, uint64_t align, BufRef *b) {
    b->zero = 0; b->size = size;
    if (g_cb_pf_mode < 0) cb_pf_skip(addr, size);
    int pf = g_cb_pf_mode;                         /* WT_VK_CBPF: 0 off, 2 test: every range the filter passes is checked against the walks */
    if (pf && !cb_pf_any(addr, size)) {
        if (pf == 2) {
            static int said;
            for (int n = 0; n < g_live_n; n++) { CB *c = &g_cb[g_live_idx[n]]; if (c->state == 1 && addr < c->addr + c->size && c->addr < addr + size && !said++) printf("nvn_vk_cbpf: FAILED: range %llx +%llx is in live buffer %llx +%llx\n", (unsigned long long)addr, (unsigned long long)size, (unsigned long long)c->addr, (unsigned long long)c->size); }
            for (int n = 0; n < g_kept_n; n++) { CB *c = &g_cb[g_kept_idx[n]]; if (c->state >= 3 && addr < c->addr + c->size && c->addr < addr + size && !said++) printf("nvn_vk_cbpf: FAILED: range %llx +%llx is in kept buffer %llx +%llx\n", (unsigned long long)addr, (unsigned long long)size, (unsigned long long)c->addr, (unsigned long long)c->size); }
        }
        b->off = ring_put(addr, size); b->buf = R.ring;      /* in this order: a ring wrap submits */
        return 0;
    }
    if (g_cb_bound < 0) g_cb_bound = !(getenv("WT_VK_CBBOUND") && !atoi(getenv("WT_VK_CBBOUND")));      /* round 16, default 1 (=0: cb_inside / cb_overlap are asked for every range as before): a range outside the bounds of the live buffers cannot be inside or overlap one. Proof of the picture: run p16_h_bf5 (old path + this) = p16_d_bfd (this off), all pixels, three frames. NOTE for picture tests on battle_field: the picture has two forms that alternate with the PRESENTED frame number (17-19 % of the pixels, small differences): compare shots whose "saved at presented frame" numbers have the same parity. */
    if (g_cb_live && (!g_cb_bound || (addr < g_live_hi && addr + size > g_live_lo))) {
        CB *c = cb_inside(addr, size);
        if (c && (addr - c->addr) % align == 0) { b->buf = c->buf; b->off = addr - c->addr; return 1; }
        if (cb_overlap(addr, size)) cb_sync();
    }
    if (g_cb_nkept && addr < g_kept_hi && addr + size > g_kept_lo) {
        /* WT_VK_CBKEEP: guest memory would be read. A kept buffer that CONTAINS the range holds exactly the bytes the old
         * path would have copied back and streamed (unless the game wrote into the range since: asked once per batch):
         * it is bound as it is (WT_VK_CBDRAW=0: it lands first and the range is streamed; landing reads device
         * memory, up to 19 ms: runs p16_e_bfe / p16t_bf_d). Any other overlap: the buffer lands first. */
        static int on = -1;
        if (on < 0) on = !(getenv("WT_VK_CBDRAW") && !atoi(getenv("WT_VK_CBDRAW")));
        if (on) for (int n = cb_kept_from(addr, size); n < g_kept_n && g_kept_key[n] < addr + size; n++) {
            CB *k = &g_cb[g_kept_idx[n]];
            if (k->state != 3 || addr < k->addr || addr + size > k->addr + k->size || (addr - k->addr) % align) continue;
            if (k->wchk != g_cb_batch) { k->wchk = g_cb_batch; k->wrote = (uint8_t)(g_cb_ww > 0 && cb_guest_wrote(k)); }
            if (k->wrote) break;
            b->buf = k->buf; b->off = addr - k->addr; k->touch = 1; g_ck_drawn++;
            return 1;
        }
        cb_kept_range(addr, size, 1);
    }
    b->off = ring_put(addr, size); b->buf = R.ring;      /* in this order: a ring wrap submits */
    return 0;
}
