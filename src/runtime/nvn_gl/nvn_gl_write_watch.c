/*
 * CerezaPC NVN OpenGL Backend — Memory Write-Watch Tracking & Invalidation
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---- which texture memory did the game write? (P3)
 * A texture's texels are guest memory, and NVN has no call that says "I changed them", so every texture bound in a batch
 * used to be hashed in every batch (35 MB per frame in a battle; large block-linear ones were only sampled, so a small
 * change could be missed). The game's heap is reserved with MEM_WRITE_WATCH (nnsdk.c, nn::os::AllocateAddressRegion):
 * GetWriteWatch names the pages written since the previous question. Rule:
 *   - no page of the texture's range written since this texture was last looked at -> the GL copy is current, nothing to do;
 *   - otherwise the whole range is hashed (every word) and uploaded if the hash changed, as before.
 * Asking resets the answer for those pages, and two textures can share a page (small textures) or the whole range (two
 * NVN textures on the same storage), so every written page gets a stamp in a table and a texture compares the newest stamp
 * of its pages with the stamp it saw last. Memory that is not write-watched (the image's own data, host heap) is hashed
 * as before. WT_NO_WRITEWATCH=1 restores the old behaviour everywhere. Render thread only. */
#define WW_SLOTS (1u << 20)
static struct { uint64_t page; uint64_t stamp; } *g_ww_tab;
static uint64_t g_ww_stamp, g_ww_used, g_ww_floor;       /* g_ww_floor: stamp given to every page when the table had to be emptied */
static int g_ww_off = -1;
static LONG64 g_ww_clean, g_ww_dirty, g_ww_unwatched, g_ww_tm[10];     /* [4..8]: ww_tex_newest's counts (WT_VK_PREPTIME) */
static uint64_t *ww_slot(uint64_t page, int insert) {
    for (unsigned h = (unsigned)((page * 0x9E3779B97F4A7C15ULL) >> 44);; h = (h + 1) & (WW_SLOTS - 1)) {
        if (g_ww_tab[h].page == page) return &g_ww_tab[h].stamp;
        if (!g_ww_tab[h].page) {
            if (!insert) return NULL;
            g_ww_tab[h].page = page; g_ww_used++;
            return &g_ww_tab[h].stamp;
        }
    }
}
/* [Recomps#1] finding 140: a page's stamp is also given to its 4 MB region, a key of its own in the same table (the vertex
 * buffers kept on the GPU, nvn_vk_draw.c, ask once per region for all the buffers in it) */
#define WW_REGION(pg) ((pg) >> 10 | 1ull << 62)
#define WW_BLOCK(pg) ((pg) >> 4 | 1ull << 61)      /* [Recomps#1] finding 145: and to its 64 KB block (ww_tex_newest) */
static int g_ww_tmon = -1;
static ULONG_PTR g_ww_found;                       /* the pages the last question found written */
static void ww_init(void) {
    if (g_ww_off < 0) { g_ww_off = getenv("WT_NO_WRITEWATCH") != NULL; g_ww_tab = calloc(WW_SLOTS, sizeof *g_ww_tab); g_ww_stamp = 1; }
    if (g_ww_tmon < 0) g_ww_tmon = getenv("WT_VK_PREPTIME") && atoi(getenv("WT_VK_PREPTIME"));
}
/* Asks Windows which pages of [p, p+n) were written since the last question; they (and their blocks and regions) get a new
 * stamp. 0 = the memory is not write-watched. */
static int ww_ask(const uint8_t *p, size_t n) {
    static void *pages[16384];
    ULONG_PTR count, cap;
    DWORD gran = 0;
    LONG64 t0 = g_ww_tmon ? pf_now() : 0;
    /* [Recomps#1] finding 93: the list offered is as long as the range has pages, not 16384 entries: the time of a question
     * follows the length of the list (scratchpad test: 54 pages asked with room for 16384 = 4.9 us, for 64 = 1.2 us); the
     * render thread asked 84 (tutorial) to 282 (first fight) times per frame, 0.43 / 1.6 ms */
    cap = (ULONG_PTR)((((uintptr_t)p + n - 1) >> 12) - ((uintptr_t)p >> 12) + 1);
    if (cap > 16384) cap = 16384;
    count = cap;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, (void *)p, n, pages, &count, &gran)) return 0;
    if (g_ww_tmon) { LONG64 t1 = pf_now(); g_ww_tm[0] += t1 - t0; t0 = t1; g_ww_tm[2]++; g_ww_tm[3] += (LONG64)(((uintptr_t)p + n - 1) >> 12) - (LONG64)((uintptr_t)p >> 12) + 1; }
    uint64_t first = (uint64_t)(uintptr_t)p >> 12, last = ((uint64_t)(uintptr_t)p + n - 1) >> 12;
    if (g_ww_used > WW_SLOTS / 2) { memset(g_ww_tab, 0, WW_SLOTS * sizeof *g_ww_tab); g_ww_used = 0; g_ww_floor = ++g_ww_stamp; }      /* forget: everything counts as written once */
    if (count) {
        uint64_t stamp = ++g_ww_stamp;
        if (count == cap) {                        /* more written pages than the list holds (or every page of the range): stamp the whole range */
            ResetWriteWatch((void *)p, n);
            for (uint64_t pg = first; pg <= last; pg++) *ww_slot(pg, 1) = stamp;
            for (uint64_t bk = first >> 4; bk <= last >> 4; bk++) *ww_slot(bk | 1ull << 61, 1) = stamp;
            for (uint64_t rg = first >> 10; rg <= last >> 10; rg++) *ww_slot(rg | 1ull << 62, 1) = stamp;
        } else {
            uint64_t rl = ~0ull, bl = ~0ull;       /* the list is in address order: a block / region once per run of its pages */
            for (ULONG_PTR i = 0; i < count; i++) {
                uint64_t pg = (uint64_t)(uintptr_t)pages[i] >> 12;
                *ww_slot(pg, 1) = stamp;
                if (pg >> 4 != bl) { bl = pg >> 4; *ww_slot(WW_BLOCK(pg), 1) = stamp; }
                if (pg >> 10 != rl) { rl = pg >> 10; *ww_slot(WW_REGION(pg), 1) = stamp; }
            }
        }
    }
    g_ww_found = count;
    if (g_ww_tmon) g_ww_tm[1] += pf_now() - t0;
    return 1;
}
/* The newest stamp of the keys first..last (| tag) in the table: the floor for a key not in it */
static uint64_t ww_stamps(uint64_t first, uint64_t last, uint64_t tag) {
    uint64_t newest = g_ww_floor ? g_ww_floor : 1;
    for (uint64_t k = first; k <= last; k++) { uint64_t *s = ww_slot(k | tag, 0); if (s && *s > newest) newest = *s; }
    return newest;
}
/* Newest write stamp of the pages of [p, p+n), or 0 when the memory is not write-watched. Never returns less than 1 otherwise. */
static uint64_t ww_newest(const uint8_t *p, size_t n) {
    ww_init();
    if (g_ww_off || !n || !ww_ask(p, n)) return 0;
    LONG64 t0 = g_ww_tmon ? pf_now() : 0;
    uint64_t newest = ww_stamps((uint64_t)(uintptr_t)p >> 12, ((uint64_t)(uintptr_t)p + n - 1) >> 12, 0);
    if (g_ww_tmon) g_ww_tm[1] += pf_now() - t0;
    return newest;
}
/* WT_VK_PREPTIME: ticks in GetWriteWatch, ticks in the stamp table, questions, pages asked about; [4..8] (finding 145,
 * ww_tex_newest below): cluster questions, texture checks answered by their blocks' stamps, by their pages', textures that
 * asked for themselves, written pages the cluster questions found */
const LONG64 *nvn_front_ww_times(void) { return g_ww_tm; }
/* Round 16 (nvn_vk_draw.c, WT_VK_CBKEEP): the same question for any guest range: has the CPU written a page of it since
 * the stamp the caller remembers? 0 = the memory is not write-watched. Render thread only. */
uint64_t nvn_front_mem_newest(const void *p, size_t n) { return ww_newest(p, n); }
/* [Recomps#1] finding 140 (nvn_vk_draw.c, the vertex buffers kept on the GPU): nvn_front_mem_region asks about a whole range
 * at once (a 4 MB region holding many vertex buffers) and returns the newest stamp of its regions, 0 = not write-watched
 * (ask = 0: the stamp only, from the table);
 * nvn_front_mem_stamp = the newest stamp of a range's pages from the table, without asking (after the question for its
 * region); nvn_front_mem_now = the newest stamp given so far: a page written after it gets a newer one. Render thread only. */
uint64_t nvn_front_mem_region(const void *p, size_t n, int ask) {      /* ask = 0: only the table (the region was asked about) */
    ww_init();
    if (g_ww_off || !n || (ask && !ww_ask(p, n))) return 0;
    return ww_stamps((uint64_t)(uintptr_t)p >> 22, ((uint64_t)(uintptr_t)p + n - 1) >> 22, 1ull << 62);
}
uint64_t nvn_front_mem_stamp(const void *p, size_t n) {
    ww_init();
    return g_ww_off || !n ? 0 : ww_stamps((uint64_t)(uintptr_t)p >> 12, ((uint64_t)(uintptr_t)p + n - 1) >> 12, 0);
}
uint64_t nvn_front_mem_now(void) { ww_init(); return g_ww_stamp; }
/* [Recomps#1] finding 145 (cut C of finding 142): the textures a batch draws with were asked about one by one: ~340 questions a
 * fight frame at 120 fps (one batch a frame), each a GetWriteWatch of ~0.6 us + ~5 ns a page, then a walk over the texture's
 * pages in the stamp table, 0.4-0.5 ms of the render thread a frame. Two changes; WT_VK_TEXCLUSTER=0: both off.
 * 1. Clusters: the ranges the previous batch checked (98.6 % of a frame's textures were checked the frame before), sorted and
 *    joined where less than 256 KB apart (~50 clusters for ~340 textures), are asked about whole, once per batch and again
 *    after each of our own writes into guest memory (gen = nvn_vk_draw.c's R.gen): one question for every texture inside
 *    one. The question stamps every written page of the cluster, so a texture checked later in the batch reads the table as
 *    after its own question. Writes the game makes after the question are seen at the next batch, as writes after a
 *    texture's own question were. A texture in no cluster (new in this batch), or in one Windows cannot be asked about whole
 *    (the edge of an allocation), asks for itself as before.
 * 2. A page's stamp is also its 64 KB block's (ww_ask): when no block of the texture has a stamp newer than the newest one
 *    given out at its last look (*at, Tex.ww_at), none of its pages has one: unchanged without the walk. Otherwise (and with
 *    seen = 0) the walk, as before. (Asking whole 4 MB regions was measured slower: ~6 us a question; and a 4 MB region of a
 *    texture had a newer stamp than the texture had seen in 96 % of the checks.) */
#define TCL_N 4096
#define TCL_GAP (256u << 10)
static struct { uint64_t lo, hi; } g_tcl_seen[TCL_N], g_tcl[TCL_N];      /* the ranges this batch checked; the clusters of the last batch's */
static struct { uint32_t serial, gen; int bad; } g_tcl_q[TCL_N];        /* a cluster's last question; bad: Windows refused it */
static int g_tcl_nseen, g_tcl_n, g_tcl_on = -1;
static uint32_t g_tcl_serial;
int nvn_vk_cutc_live(void);                        /* nvn_vk_draw.c: TEST ONLY WT_VK_CUTC_ALT */
static int tcl_cmp(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static void tcl_build(void) {                      /* a new batch: the clusters of the ranges the last one checked */
    qsort(g_tcl_seen, (size_t)g_tcl_nseen, sizeof g_tcl_seen[0], tcl_cmp);
    g_tcl_n = 0;
    for (int i = 0; i < g_tcl_nseen; i++) {
        if (g_tcl_n && g_tcl_seen[i].lo <= g_tcl[g_tcl_n - 1].hi + TCL_GAP) { if (g_tcl_seen[i].hi > g_tcl[g_tcl_n - 1].hi) g_tcl[g_tcl_n - 1].hi = g_tcl_seen[i].hi; }
        else g_tcl[g_tcl_n++] = g_tcl_seen[i];
    }
    memset(g_tcl_q, 0, sizeof g_tcl_q[0] * (size_t)g_tcl_n);      /* serial 0: never asked (g_serial starts at 1) */
    g_tcl_nseen = 0;
}
static int tcl_find(uint64_t lo, uint64_t hi) {   /* the cluster holding [lo, hi), -1 = none */
    int a = 0, b = g_tcl_n - 1, r = -1;
    while (a <= b) { int m = (a + b) / 2; if (g_tcl[m].lo <= lo) { r = m; a = m + 1; } else b = m - 1; }
    return r >= 0 && hi <= g_tcl[r].hi ? r : -1;
}
static uint64_t ww_tex_newest(const uint8_t *p, size_t n, uint64_t seen, uint64_t *at, uint32_t gen) {
    ww_init();
    if (g_tcl_on < 0) g_tcl_on = !(getenv("WT_VK_TEXCLUSTER") && !atoi(getenv("WT_VK_TEXCLUSTER")));
    if (!g_tcl_on || !nvn_vk_cutc_live()) { *at = 0; return ww_newest(p, n); }
    if (g_ww_off || !n) return 0;
    uint64_t lo = (uint64_t)(uintptr_t)p, hi = lo + n;
    int c, asked = 0;
    if (g_tcl_serial != g_serial) { tcl_build(); g_tcl_serial = g_serial; }
    if (g_tcl_nseen < TCL_N) { g_tcl_seen[g_tcl_nseen].lo = lo; g_tcl_seen[g_tcl_nseen++].hi = hi; }
    if ((c = tcl_find(lo, hi)) >= 0 && !g_tcl_q[c].bad) {
        if (g_tcl_q[c].serial != g_serial || g_tcl_q[c].gen != gen) {
            g_tcl_q[c].serial = g_serial; g_tcl_q[c].gen = gen;
            if (ww_ask((const uint8_t *)(uintptr_t)g_tcl[c].lo, (size_t)(g_tcl[c].hi - g_tcl[c].lo))) { g_ww_tm[4]++; g_ww_tm[8] += (LONG64)g_ww_found; }
            else g_tcl_q[c].bad = 1;
        }
        asked = !g_tcl_q[c].bad;
    }
    if (!asked) { if (!ww_ask(p, n)) { *at = 0; return 0; } g_ww_tm[7]++; }
    LONG64 t0 = g_ww_tmon ? pf_now() : 0;
    uint64_t newest;
    if (seen && *at && ww_stamps(lo >> 16, (hi - 1) >> 16, 1ull << 61) <= *at) { newest = seen; g_ww_tm[5]++; }
    else { newest = ww_stamps(lo >> 12, (hi - 1) >> 12, 0); g_ww_tm[6]++; }
    *at = g_ww_stamp;
    if (g_ww_tmon) g_ww_tm[1] += pf_now() - t0;
    return newest;
}

