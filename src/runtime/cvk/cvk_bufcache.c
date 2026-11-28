/*
 * CerezaPC cvk — large read-only guest buffers kept across submits (cvk_buf.c copy, for ranges no shader writes).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * Measured on a heavy stage (~1250 draws a frame): ~10-17 MB of guest buffers copied into the ring every frame, 88 % of
 * the bytes of copies of 16 KiB or more the same range with the same bytes as in the submit before (geometry, constant
 * tables). Such a copy gets a persistent home here, keyed by (address, size); at its next use the write watch says
 * whether the CPU wrote a page of it since, and if not its span is used again with no memcpy.
 *   - In place: a stale entry is copied again into its home only when neither slot in flight uses it (cvk_exec.c keeps
 *     two submits in flight); else the caller copies into the ring as before.
 *   - Hot ranges: a query re-arms the watch on the pages written, and the CPU's next write there faults; a range found
 *     written 3 submits in a row is left to the ring (no query) for the next 64 submits.
 *   - Full (CVK_CACHE_BYTES): no new entries; everything is dropped once no slot in flight uses an entry.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_draw.h"

#define CVK_CACHE_MIN (16u << 10)               /* below this a memcpy costs less than the watch's question */
#define CVK_CACHE_CHUNK (64ull << 20)
#define CVK_CACHE_CHUNKS 4                      /* CVK_CACHE_BYTES: 256 MiB */
#define CVK_CACHE_SLOTS 16384                   /* entries (power of 2), open addressing */
#define CVK_CACHE_ALIGN 256u
#define CVK_CACHE_HOT_RUN 3
#define CVK_CACHE_HOT_SKIP 64

typedef struct {
    uint64_t addr, size, skip_until;
    VkDeviceSize off;
    uint32_t seen, check_gen;
    uint8_t chunk, dirty_run, used[CVK_EXEC_SLOTS], valid;
} Entry;

typedef struct { VkBuffer buf; uint8_t *map; VkDeviceSize used; } Arena;

static Entry g_e[CVK_CACHE_SLOTS];
static Arena g_arena[CVK_CACHE_CHUNKS];
static int g_narena, g_full;
static long g_inuse[CVK_EXEC_SLOTS], g_nentries;
static uint64_t g_seq = 1;
static long g_hits, g_misses_new, g_refreshed, g_hot_skips, g_busy, g_resets;
static uint64_t g_bytes_saved;

static Entry *find(uint64_t addr, uint64_t size, int add) {
    uint32_t h = (uint32_t)(((addr >> 8) ^ (size * 0x9e3779b97f4a7c15ull)) & (CVK_CACHE_SLOTS - 1));
    for (uint32_t k = 0; k < 32; k++) {
        Entry *e = &g_e[(h + k) & (CVK_CACHE_SLOTS - 1)];
        if (e->valid && e->addr == addr && e->size == size) return e;
        if (!e->valid) return add ? e : NULL;
    }
    return NULL;                                 /* a long chain: the ring copies it */
}

/* room for size bytes in the arena; 0 when full */
static int place(uint64_t size, uint8_t *chunk, VkDeviceSize *off) {
    VkDeviceSize need = (size + CVK_CACHE_ALIGN - 1) & ~(VkDeviceSize)(CVK_CACHE_ALIGN - 1);
    if (need > CVK_CACHE_CHUNK) return 0;
    for (int i = 0; i < g_narena; i++) {
        if (g_arena[i].used + need <= CVK_CACHE_CHUNK) {
            *chunk = (uint8_t)i;
            *off = g_arena[i].used;
            g_arena[i].used += need;
            return 1;
        }
    }
    if (g_narena == CVK_CACHE_CHUNKS) return 0;
    Arena *a = &g_arena[g_narena];
    a->map = cvk_buf_persistent(CVK_CACHE_CHUNK, &a->buf);
    if (!a->map) return 0;
    a->used = need;
    *chunk = (uint8_t)g_narena++;
    *off = 0;
    return 1;
}

static void use(Entry *e, int slot, uint32_t gen, CvkSpan *out, uint8_t **host) {
    if (!e->used[slot]) {
        e->used[slot] = 1;
        g_inuse[slot]++;
    }
    e->check_gen = gen;
    out->buf = g_arena[e->chunk].buf;
    out->off = e->off;
    out->size = e->size;
    *host = g_arena[e->chunk].map + e->off;
}

/* the guest bytes into the entry's home; the watch's epoch after it (a write from now on makes it stale) */
static void fill(Entry *e) {
    (void)cvk_watch_written(e->addr, e->size, 0);            /* takes the writes so far, so `seen` covers them */
    memcpy(g_arena[e->chunk].map + e->off, (const void *)(uintptr_t)e->addr, (size_t)e->size);
    e->seen = cvk_watch_epoch();
}

/* cvk_buf.c copy, for a range read (not written) in this submit: 1 = served from the cache (out, host set) */
static int cache_on(void) {
    static int on = -1;                          /* read once: getenv is not for the draw path */
    if (on < 0) {
        const char *v = getenv("CVK_BUFCACHE");
        on = !(v && v[0] == '0');
        LOG_I("CVK", "buffer cache: %s", on ? "on (large read-only copies kept across submits)" : "off (CVK_BUFCACHE=0)");
    }
    return on;
}

int cvk_bufcache_get(uint64_t addr, uint64_t size, int slot, uint32_t gen, CvkSpan *out, uint8_t **host) {
    if (size < CVK_CACHE_MIN || !cache_on() || slot < 0 || slot >= CVK_EXEC_SLOTS || !cvk_watch_covers(addr, size)) return 0;
    Entry *e = find(addr, size, 0);
    if (!e) {
        if (g_full) return 0;
        e = find(addr, size, 1);
        if (!e) return 0;
        uint8_t chunk;
        VkDeviceSize off;
        if (!place(size, &chunk, &off)) {
            g_full = 1;
            return 0;
        }
        memset(e, 0, sizeof *e);
        e->addr = addr;
        e->size = size;
        e->chunk = chunk;
        e->off = off;
        e->valid = 1;
        g_nentries++;
        fill(e);
        g_misses_new++;
        use(e, slot, gen, out, host);
        return 1;
    }
    if (e->skip_until > g_seq) {
        g_hot_skips++;
        return 0;
    }
    if (e->used[slot] && e->check_gen == gen) {              /* checked already in this submit, nothing changed since */
        use(e, slot, gen, out, host);
        return 1;
    }
    if (!cvk_watch_written(addr, size, e->seen)) {
        e->dirty_run = 0;
        if (!e->used[slot]) {                                /* the copy this submit would have made */
            g_hits++;
            g_bytes_saved += size;
        }
        use(e, slot, gen, out, host);
        return 1;
    }
    if (++e->dirty_run >= CVK_CACHE_HOT_RUN) {
        e->skip_until = g_seq + CVK_CACHE_HOT_SKIP;
        e->dirty_run = 0;
        g_hot_skips++;
        return 0;
    }
    for (int s = 0; s < CVK_EXEC_SLOTS; s++) {
        if (e->used[s]) {                                    /* a draw recorded earlier, or the GPU, reads the old bytes */
            g_busy++;
            return 0;
        }
    }
    fill(e);
    g_refreshed++;
    use(e, slot, gen, out, host);
    return 1;
}

/* cvk_buf_reset_slot: the slot's submit is done; its entries are free to change (and all, once full and unused) */
void cvk_bufcache_slot_done(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    g_seq++;
    if (g_inuse[slot]) {
        for (int i = 0; i < CVK_CACHE_SLOTS; i++) g_e[i].used[slot] = 0;
        g_inuse[slot] = 0;
    }
    if (!g_full) return;
    for (int s = 0; s < CVK_EXEC_SLOTS; s++) {
        if (g_inuse[s]) return;
    }
    memset(g_e, 0, sizeof g_e);                              /* the arena stays allocated, empty */
    for (int i = 0; i < g_narena; i++) g_arena[i].used = 0;
    g_nentries = 0;
    g_full = 0;
    g_resets++;
}

void cvk_bufcache_report(FILE *out) {
    fprintf(out, "cvk: buffer cache (copies of %u KiB or more kept across submits): %ld hits in a submit (%llu MiB not copied), %ld new, "
                 "%ld copied again, %ld left to the ring as hot, %ld in use when stale, %ld entries, %d x 64 MiB, %ld resets\n",
            CVK_CACHE_MIN >> 10, g_hits, (unsigned long long)(g_bytes_saved >> 20), g_misses_new, g_refreshed, g_hot_skips,
            g_busy, g_nentries, g_narena, g_resets);
}
