/*
 * CerezaPC cvk — guest buffers (vertex, index, uniform, storage, constants) as the GPU reads them.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * Each draw copies the guest ranges it reads into a ring of host-visible, host-cached chunks at the moment the commands
 * are replayed, which is when NVN's GPU would read them. Cached system memory, not VRAM through resizable BAR: what a
 * shader writes is read back by the CPU after the submit (cvk_buf_reset), and the CPU reads VRAM uncached, slowly (the
 * dialogue of the first level: about 420 ms per frame copying back from VRAM, 0-1 ms from cached memory). A range is copied once
 * per submit (cvk_buf_invalidate forgets the copies when guest memory changes inside the submit:
 * UpdateUniformBuffer). The chunks are reused after the submit's wait (cvk_buf_reset).
 * shortcut: every range is copied at every submit; a cache with the write watch replaces it if the copies are measured
 * to cost (cvk_buf_report: bytes per submit).
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_draw.h"

#define CVK_CHUNK (64ull << 20)
#define CVK_CHUNKS 64
#define CVK_ALIGN 256u
#define CVK_DEDUPE 8192             /* hash slots of the per-submit copies (power of 2) */
#define CVK_DEDUPE_PROBE 4
#define CVK_DUMMY_BYTES 65536
#define CVK_RESIDENT_MIN (1ull << 20)
#define CVK_RESIDENTS 8
#define CVK_WRITTEN 4096

typedef struct { VkBuffer buf; VkDeviceMemory mem; uint8_t *map; VkDeviceSize cap, used; } Chunk;
typedef struct { uint64_t addr, size; CvkSpan span; uint8_t *host; uint32_t gen; } Copy;
typedef struct { uint64_t addr, size; CvkSpan span; uint8_t *host; } Written;       /* copied back after the submit */

/* Large ranges a shader writes (e.g. particle buffers: 19.2 and 6.4 MB every frame) keep a resident buffer across
 * submits: guest memory is copied in only when the write watch reports a CPU write, and nothing is copied back.
 * shortcut: the CPU reading such a range sees what it had before the GPU's writes; none seen (the game's CPU never
 * wrote them after the first copy in a whole level); copy back the range at its read if one turns up. */
typedef struct { uint64_t addr, size, last_submit; Chunk c; uint32_t seen; int valid, used; } Resident;

static Resident g_res[CVK_RESIDENTS];
static uint64_t g_res_lo = UINT64_MAX, g_res_hi, g_submit_seq = 1;
static int g_nres;
static long g_res_fresh, g_res_kept, g_res_evict;

static Chunk g_chunk[CVK_CHUNKS];
static int g_nchunk, g_cur;
static Copy g_copy[CVK_DEDUPE];
static uint32_t g_gen = 1;
static Written g_w[CVK_WRITTEN];
static int g_nw;
static uint64_t g_w_lo = UINT64_MAX, g_w_hi;
static long g_copies, g_reused, g_failed, g_big, g_inside, g_written, g_wfull;
static uint64_t g_wbytes, g_bytes, g_bytes_max;

static void chunk_free(Chunk *c) {
    if (c->map) vkUnmapMemory(g_cvk.dev, c->mem);
    if (c->mem) vkFreeMemory(g_cvk.dev, c->mem, NULL);
    if (c->buf) vkDestroyBuffer(g_cvk.dev, c->buf, NULL);
    memset(c, 0, sizeof *c);
}

static int chunk_make(Chunk *c, VkDeviceSize cap) {
    memset(c, 0, sizeof *c);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = cap,
                             .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &c->buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, c->buf, &req);
    VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = cvk_memory_type(req.memoryTypeBits, host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type == UINT32_MAX) type = cvk_memory_type(req.memoryTypeBits, host);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = type};
    void *p = NULL;
    if (type == UINT32_MAX || vkAllocateMemory(g_cvk.dev, &ai, NULL, &c->mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_cvk.dev, c->buf, NULL);
        c->buf = VK_NULL_HANDLE;
        return 0;
    }
    vkBindBufferMemory(g_cvk.dev, c->buf, c->mem, 0);
    if (vkMapMemory(g_cvk.dev, c->mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
        chunk_free(c);
        return 0;
    }
    c->map = p;
    c->cap = cap;
    return 1;
}

void *cvk_buf_alloc(VkDeviceSize size, CvkSpan *out) {
    VkDeviceSize need = (size + CVK_ALIGN - 1) & ~(VkDeviceSize)(CVK_ALIGN - 1);
    if (!need) need = CVK_ALIGN;
    while (g_cur < g_nchunk && g_chunk[g_cur].used + need > g_chunk[g_cur].cap) g_cur++;
    if (g_cur == g_nchunk) {
        VkDeviceSize cap = need > CVK_CHUNK ? need : CVK_CHUNK;
        if (g_nchunk == CVK_CHUNKS || !chunk_make(&g_chunk[g_nchunk], cap)) {
            g_failed++;
            return NULL;
        }
        if (cap > CVK_CHUNK) g_big++;
        g_nchunk++;
    }
    Chunk *c = &g_chunk[g_cur];
    out->buf = c->buf;
    out->off = c->used;
    out->size = size;
    c->used += need;
    g_bytes += need;
    return c->map + out->off;
}

static int span_slice(uint64_t addr, uint64_t size, uint64_t base, uint64_t base_size, VkBuffer buf,
                      VkDeviceSize base_off, uint8_t *map, VkDeviceSize align, CvkSpan *out, uint8_t **host) {
    if (addr < base || size > base_size || addr - base > base_size - size) return 0;
    uint64_t d = addr - base;
    if (align > 1 && (base_off + d) % align) return 0;
    out->buf = buf;
    out->off = base_off + d;
    out->size = size;
    if (host) *host = map + d;
    return 1;
}

static VkDeviceSize res_align(int for_write) {
    VkDeviceSize a = g_cvk.props.limits.minStorageBufferOffsetAlignment;
    if (a < 4) a = 4;
    if (!for_write && g_cvk.props.limits.minUniformBufferOffsetAlignment > a) {
        a = g_cvk.props.limits.minUniformBufferOffsetAlignment;
    }
    return a;
}

static void res_bounds(void) {
    g_nres = 0;
    g_res_lo = UINT64_MAX;
    g_res_hi = 0;
    for (int i = 0; i < CVK_RESIDENTS; i++) {
        if (!g_res[i].valid) continue;
        g_nres++;
        if (g_res[i].addr < g_res_lo) g_res_lo = g_res[i].addr;
        if (g_res[i].addr + g_res[i].size > g_res_hi) g_res_hi = g_res[i].addr + g_res[i].size;
    }
}

static void res_evict(Resident *r) {
    chunk_free(&r->c);
    memset(r, 0, sizeof *r);
    g_res_evict++;
}

static Resident *res_find(uint64_t addr, uint64_t size) {
    if (!g_nres || addr < g_res_lo || addr >= g_res_hi || size > g_res_hi - addr) return NULL;
    for (int i = 0; i < CVK_RESIDENTS; i++) {
        Resident *r = &g_res[i];
        if (r->valid && addr >= r->addr && size <= r->size && addr - r->addr <= r->size - size) return r;
    }
    return NULL;
}

static Resident *res_alloc(uint64_t addr, uint64_t size) {
    Resident *slot = NULL;
    /* Evict any idle resident that overlaps [addr, addr + size) so two slots never alias the same guest range. */
    for (int i = 0; i < CVK_RESIDENTS; i++) {
        Resident *r = &g_res[i];
        if (!r->c.buf) continue;
        if (r->addr < addr + size && addr < r->addr + r->size) {
            if (r->used) return NULL;
            res_evict(r);
            slot = r;
            break;
        }
    }
    for (int i = 0; i < CVK_RESIDENTS && !slot; i++) {
        if (!g_res[i].c.buf) slot = &g_res[i];
    }
    if (!slot) {
        for (int i = 0; i < CVK_RESIDENTS; i++) {
            if (!g_res[i].used && (!slot || g_res[i].last_submit < slot->last_submit)) slot = &g_res[i];
        }
        if (!slot) return NULL;
        res_evict(slot);
    }
    if (!chunk_make(&slot->c, size)) {
        res_bounds();
        return NULL;
    }
    slot->addr = addr;
    slot->size = size;
    slot->last_submit = g_submit_seq;
    LOG_I("CVK", "resident written buffer %d: %llx, %llu bytes", (int)(slot - g_res), (unsigned long long)addr,
          (unsigned long long)size);
    return slot;
}

static void res_sync(Resident *r) {
    if (r->used) return;
    int first = !r->valid;
    int dirty = cvk_watch_written(r->addr, r->size, r->seen);
    if (first || dirty) {
        memcpy(r->c.map, (const void *)(uintptr_t)r->addr, (size_t)r->size);
        g_res_fresh++;
        if (first) cvk_buf_invalidate();
    } else {
        g_res_kept++;
    }
    r->seen = cvk_watch_epoch();
    r->valid = 1;
    r->used = 1;
    r->last_submit = g_submit_seq;
    if (first) res_bounds();
}

static int res_subspan(Resident *r, uint64_t addr, uint64_t size, int for_write, CvkSpan *out, uint8_t **host) {
    res_sync(r);
    if (span_slice(addr, size, r->addr, r->size, r->c.buf, 0, r->c.map, res_align(for_write), out, host)) return 1;
    uint8_t *dst = cvk_buf_alloc(size, out);
    if (!dst) return 0;
    memcpy(dst, r->c.map + (addr - r->addr), (size_t)size);
    if (host) *host = dst;
    return 1;
}

/* a range inside one the GPU writes in this submit: that span, so the reader sees the writes (lesson 2 of cvk.h) */
static int inside_written(uint64_t addr, uint64_t size, CvkSpan *out, uint8_t **host) {
    if (!g_nw || addr < g_w_lo || addr >= g_w_hi || size > g_w_hi - addr) return 0;
    VkDeviceSize align = g_cvk.props.limits.minStorageBufferOffsetAlignment;
    for (int i = g_nw - 1; i >= 0; i--) {
        const Written *w = &g_w[i];
        if (span_slice(addr, size, w->addr, w->size, w->span.buf, w->span.off, w->host, align, out, host)) {
            g_inside++;
            return 1;
        }
    }
    return 0;
}

/* a read of a range inside a resident one: its span when the offset suits any binding, else a copy of its bytes */
static int inside_resident(uint64_t addr, uint64_t size, CvkSpan *out, uint8_t **host) {
    Resident *r = res_find(addr, size);
    return r ? res_subspan(r, addr, size, 0, out, host) : 0;
}

static int copy(uint64_t addr, uint64_t size, CvkSpan *out, uint8_t **host) {
    if (addr < 0x1000 || !size || size > (1ull << 30)) return 0;
    uint32_t h = (uint32_t)(((addr >> 4) ^ (size * 0x9e3779b97f4a7c15ull)) & (CVK_DEDUPE - 1));
    Copy *slot = NULL;
    for (uint32_t k = 0; k < CVK_DEDUPE_PROBE; k++) {
        Copy *e = &g_copy[(h + k) & (CVK_DEDUPE - 1)];
        if (e->gen == g_gen && e->addr == addr && e->size == size) {
            *out = e->span;
            *host = e->host;
            g_reused++;
            return 1;
        }
        if (!slot && e->gen != g_gen) slot = e;
    }
    if (inside_written(addr, size, out, host) || inside_resident(addr, size, out, host)) return 1;
    uint8_t *dst = cvk_buf_alloc(size, out);
    if (!dst) return 0;
    memcpy(dst, (const void *)(uintptr_t)addr, (size_t)size);
    if (!slot) slot = &g_copy[(h + ((uint32_t)g_copies & (CVK_DEDUPE_PROBE - 1))) & (CVK_DEDUPE - 1)];
    *slot = (Copy){addr, size, *out, dst, g_gen};
    *host = dst;
    g_copies++;
    return 1;
}

int cvk_buf_copy(uint64_t addr, uint64_t size, CvkSpan *out) {
    uint8_t *host;
    return copy(addr, size, out, &host);
}

/* a range a shader writes: copied like any other, and back into guest memory after the submit (cvk_buf_reset) */
int cvk_buf_copy_w(uint64_t addr, uint64_t size, CvkSpan *out) {
    if (addr < 0x1000 || !size || size > (1ull << 30)) return 0;
    Resident *r = res_find(addr, size);
    if (r) return res_subspan(r, addr, size, 1, out, NULL);   /* stays in or reads from resident: no copy back */
    if (size >= CVK_RESIDENT_MIN) {
        r = res_alloc(addr, size);
        if (r) {
            res_sync(r);
            *out = (CvkSpan){r->c.buf, 0, size};
            return 1;                                /* stays in its resident buffer: no copy back */
        }
    }
    uint8_t *host;
    if (!copy(addr, size, out, &host)) return 0;
    for (int i = 0; i < g_nw; i++) {
        if (g_w[i].addr == addr && g_w[i].size == size && g_w[i].host == host) return 1;
    }
    if (g_nw == CVK_WRITTEN) {
        g_wfull++;                                   /* shortcut: past the table the writes stay on the GPU side */
        return 1;
    }
    g_w[g_nw++] = (Written){addr, size, *out, host};
    if (addr < g_w_lo) g_w_lo = addr;
    if (addr + size > g_w_hi) g_w_hi = addr + size;
    return 1;
}

int cvk_buf_dummy(CvkSpan *out) {
    static Chunk dummy;
    if (!dummy.buf) {
        if (!chunk_make(&dummy, CVK_DUMMY_BYTES)) return 0;
        memset(dummy.map, 0, CVK_DUMMY_BYTES);
    }
    out->buf = dummy.buf;
    out->off = 0;
    out->size = CVK_DUMMY_BYTES;
    return 1;
}

void cvk_buf_invalidate(void) {
    g_gen++;
}

uint32_t cvk_buf_submit_gen(void) {
    return (uint32_t)g_submit_seq;
}

/* After the submit's wait (the GPU's writes made visible to the host at its end, cvk_exec.c): the written ranges go
 * back into guest memory in the order they were bound, so later submits and the game's CPU code read them. */
void cvk_buf_reset(void) {
    for (int i = 0; i < g_nw; i++) {
        memcpy((void *)(uintptr_t)g_w[i].addr, g_w[i].host, (size_t)g_w[i].size);
        g_wbytes += g_w[i].size;
    }
    g_written += g_nw;
    g_nw = 0;
    g_w_lo = UINT64_MAX;
    g_w_hi = 0;
    g_submit_seq++;
    for (int i = 0; i < CVK_RESIDENTS; i++) g_res[i].used = 0;
    if (g_bytes > g_bytes_max) g_bytes_max = g_bytes;
    g_bytes = 0;
    for (int i = 0; i < g_nchunk; i++) g_chunk[i].used = 0;
    g_cur = 0;
    g_gen++;
}

void cvk_buf_report(FILE *out) {
    fprintf(out, "cvk: buffers: %ld copies, %ld reused within a submit, %ld failed; %d chunks of 64 MiB (%ld larger); "
                 "at most %llu MiB in one submit\n",
            g_copies, g_reused, g_failed, g_nchunk, g_big, (unsigned long long)(g_bytes_max >> 20));
    fprintf(out, "cvk: written buffers: %ld copied back (%llu MiB), %ld reads inside a written range, %ld past the table\n",
            g_written, (unsigned long long)(g_wbytes >> 20), g_inside, g_wfull);
    fprintf(out, "cvk: resident written buffers: %ld copied in, %ld kept (no CPU write since the last submit), %ld evicted\n",
            g_res_fresh, g_res_kept, g_res_evict);
}
