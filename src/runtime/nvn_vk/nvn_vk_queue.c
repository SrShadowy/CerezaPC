/*
 * CerezaPC Vulkan Engine — Queue Operations, Fences & Synchronization
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"
#include <sys/stat.h>

/* ---------------------------------------------------------------- the RBackend members */
static void prewarm_wait(void);
static void vk_submit(void *arg) {
    SubmitJob *j = arg;
    if (!V.alive) return;                          /* after the shutdown at exit: the device is gone */
    prewarm_wait();
    LONG64 t0 = tk();
    if (!cb_defer_pending()) cb_sync();            /* what the last batch's dispatches wrote is in guest memory before this batch reads it (keep mode: cb_defer_pending) */
    gcp_settle_done();
    g_cb_batch++;
    if (g_cb_nkept) cb_kept_age();
    else oq_poll();                                /* [Recomps#1] finding 118: finished read-backs (and counter reports) land at every batch start too, not only when kept compute buffers age */
    cb_kept_index();
    LONG64 t1 = tk();
    if (g_in_fight) { g_tl_t0 = t0; g_tl_first = g_tl_last = 0; } else g_tl_t0 = 0;
    nvn_front_batch_begin();
    R.gen++;                                       /* guest memory may have changed since the last batch */
    if (g_scan_on) { LONG64 ts = tk(); Scan s; scan_begin(&s); for (int i = 0; i < j->count; i++) scan_list(j->handles[i], 0, &s); g_tm[9] += tk() - ts; }      /* session 4: what this batch will need goes to the workers before it is replayed */
    { void nvn_front_racechk(const uint64_t *handles, int count, int phase); nvn_front_racechk(j->handles, j->count, 1);      /* round 18, TEST (WT_RACECHK) */
      for (int i = 0; i < j->count; i++) replay(j->handles[i], 0);
      nvn_front_racechk(j->handles, j->count, 2); }
    cb_batch_end();
    g_tm[7] += t1 - t0; g_tm[3] += tk() - t1;
    nvn_front_count(3, 1);
}
static void vk_submit_async(void *arg) { SubmitJob *j = arg; j->handles = (const uint64_t *)(j + 1); vk_submit(j); }
static void vk_idle(void) { if (V.alive) { cb_poll(); nvn_front_take_dead(vk_drop); } }
static void vk_housekeeping(void *arg) { (void)arg; if (V.alive) nvn_front_take_dead(vk_drop); }
static void vk_flush(void *arg) { (void)arg; if (V.alive) cmd_submit(NULL, NULL); }
static void vk_finish(void *arg) { (void)arg; if (V.alive) cmd_wait_all(); }
static void sync_ran(SyncObj *o) { if (InterlockedIncrement(&o->ran) > o->posted) o->unsafe = 1; nvn_front_done_moved(); }      /* finding 138: after s (nvn_gl.c sync_fast_done reads ran, then s); a game thread waiting for it looks again */
static void vk_fence(void *arg) { SyncJob *j = arg; if (j->o->dead || !V.alive) return; j->o->s = (void *)(uintptr_t)(cmd_submit(NULL, NULL) + 1); sync_ran(j->o); }
static void vk_sync_wait(void *arg) {
    SyncJob *j = arg;
    uint64_t want = (uint64_t)(uintptr_t)j->o->s;
    if (!want || !V.alive) { j->result = 3; return; }       /* never fenced */
    want--;
    gcp_settle_done();                             /* [witchtime] the game reads what GPU copies wrote once its fence is signalled */
    if (want <= R.done) { j->result = 0; return; }
    for (int i = 0; i < NSLOT; i++) {
        Slot *s = &R.slot[i];
        if (!s->pending || s->serial != want) continue;
        LONG64 tw0 = tk();
        VkResult r = vkWaitForFences(V.device, 1, &s->fence, VK_TRUE, j->timeout);
        if (g_tl_t0 && j->timeout) { LONG64 now = tk(); g_tl_sum[3]++; g_tl_sum[4] += now - tw0; g_tl_sum[5] += now - g_tl_t0; }
        if (r == VK_SUCCESS) { slot_wait(s); j->result = 1; cb_poll(); }      /* [Recomps#1] slot_wait: older slots and counter reports land first */ else j->result = r == VK_TIMEOUT ? 2 : 3;
        return;
    }
    j->result = 0;                                  /* its command buffer was reused: finished long ago */
}
static void vk_server_wait(void *arg) { SyncJob *j = arg; j->timeout = ~0ull; if (j->o->s) vk_sync_wait(j); j->result = j->o->s != NULL; }
static void vk_sync_drop(void *arg) { SyncObj *o = arg; o->s = NULL; }
static void vk_reset_status(void *arg) { *(int *)arg = 0; }       /* NVN_QUEUE_GET_ERROR_RESULT_GPU_NO_ERROR: a lost device ends the process with its own message */
static void vk_no_grid(void *arg) { nvn_vk_missing("nvnMultisampleStateGetSampleLocationsGrid"); ((int *)arg)[0] = ((int *)arg)[1] = 1; }

/* [Recomps#1] TEST ONLY (resolution scale, finding 83): WT_VK_DUMPTEX=<frame>,<game w>x<h>,<NVN format hex, 0 = any>[,<max>]
 * In presented frame <frame>, every image of a texture of that game size and format is copied out (level 0, layer 0, the
 * depth aspect of a depth format) after each pass that had it as a target and after each copy / downsample / clear into it;
 * the copies are written at that frame's present to WT_VK_DUMPDIR (default "dump") as d<seq>.raw (rows top first, the
 * image's own size: scaled when the texture is) with index.tsv: one line per pass of the frame (dumped or not), so two runs
 * can be compared pass by pass (scripts/dumptex_compare.py). The frame is waited for once at its present. */
typedef struct { VkBuffer buf; VMem mem; int seq, w, h, bpb, vkfmt, gw, gh, nfmt; Tex *tex; } DumpRec;
static DumpRec g_dumps[512];
static int g_dump_n = 1;                          /* [Recomps#1] TEST: WT_VK_DUMPN=<n>: n consecutive frames (index_<frame>.tsv each) */
static int g_ndump, g_dump_frame = -1, g_dump_w, g_dump_h, g_dump_fmt, g_dump_max = 400, g_dump_seq, g_dump_pass;
static FILE *g_dump_idx;
static char g_dump_dir[MAX_PATH] = "dump";
static struct { Tex *t[9]; int n, w, h, rs, ncol, draws0; } g_dp;
static void dump_init(void) {
    const char *e = getenv("WT_VK_DUMPTEX"), *d = getenv("WT_VK_DUMPDIR");
    if (!e) return;
    if (sscanf(e, "%d,%dx%d,%x,%d", &g_dump_frame, &g_dump_w, &g_dump_h, &g_dump_fmt, &g_dump_max) < 4) { printf("nvn_vk_dump: WT_VK_DUMPTEX=%s not understood (<frame>,<w>x<h>,<fmt hex>[,<max>])\n", e); return; }
    if (d) snprintf(g_dump_dir, sizeof g_dump_dir, "%s", d);
    if (getenv("WT_VK_DUMPN")) g_dump_n = atoi(getenv("WT_VK_DUMPN")) > 1 ? atoi(getenv("WT_VK_DUMPN")) : 1;
    if (g_dump_max > 512) g_dump_max = 512;
    mkdir(g_dump_dir, 0755);
    g_dump_on = 1;
    printf("nvn_vk_dump: TEST: frame %d, textures %dx%d format 0x%x, into %s\n", g_dump_frame, g_dump_w, g_dump_h, g_dump_fmt, g_dump_dir);
}
static int dump_active(void) { return g_dump_on && nvn_front_frame_next() == g_dump_frame; }
static int dump_match(Tex *t) { return t && !t->dead && t->b.width == g_dump_w && t->b.height == g_dump_h && (!g_dump_fmt || t->b.format == g_dump_fmt); }
/* TEST ONLY (WT_VK_DUMPTEXFMT): the textures a draw of the dump frame samples, kept so that a plane which is never a pass
 * target (a movie's Y / chroma, a light mask) can still be read back at the present. */
static Tex *g_dsampled[512];
static int g_nsampled;
static void dump_note_sampled(Tex *t) {
    static int want = -2;
    if (want == -2) { const char *e = getenv("WT_VK_DUMPTEXFMT"); want = e ? (int)strtol(e, NULL, 16) : -1; }
    if (want < 0 || !t || t->dead || t->b.format != want) return;
    for (int i = 0; i < g_nsampled; i++) if (g_dsampled[i] == t) return;
    if (g_nsampled < 512) g_dsampled[g_nsampled++] = t;
}
/* A block-compressed VkFormat cannot be copied out as rows of pixels (a plain format in a swizzled layout can). */
static int fmt_is_block(VkFormat f) {
    switch (f) {
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC2_UNORM_BLOCK: case VK_FORMAT_BC3_UNORM_BLOCK:
    case VK_FORMAT_BC1_RGB_SRGB_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK: case VK_FORMAT_BC2_SRGB_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK:
    case VK_FORMAT_BC4_UNORM_BLOCK: case VK_FORMAT_BC4_SNORM_BLOCK: case VK_FORMAT_BC5_UNORM_BLOCK: case VK_FORMAT_BC5_SNORM_BLOCK:
    case VK_FORMAT_BC6H_UFLOAT_BLOCK: case VK_FORMAT_BC6H_SFLOAT_BLOCK: case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK:
        return 1;
    default:
        return 0;
    }
}
static int dump_one(Tex *t) {                      /* no pass is open; returns the dump's number, -1 when none */
    VTex *vt = t->vk;
    if (!vt || g_ndump >= g_dump_max || vt->samples > 1) return -1;
    VkFlags asp = vt->aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : vt->aspect;
    int bpb = asp == VK_IMAGE_ASPECT_DEPTH_BIT ? (vt->fmt == VK_FORMAT_D16_UNORM ? 2 : 4) : vt->bpb;
    /* Block-compressed images cannot be copied as rows of pixels; a swizzled layout of a plain format can (bw / bh are the
     * block size only for the decoded ASTC ones, so a tile height of 8 in a 1-byte format is not a reason to refuse it). */
    if (asp == VK_IMAGE_ASPECT_COLOR_BIT && fmt_is_block(vt->fmt)) return -1;
    DumpRec *r = &g_dumps[g_ndump];
    uint64_t size = (uint64_t)vt->w * vt->h * bpb;
    r->buf = vbuf_new(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &r->mem);
    r->seq = g_dump_seq++; r->w = vt->w; r->h = vt->h; r->bpb = bpb; r->vkfmt = (int)vt->fmt; r->gw = t->b.width; r->gh = t->b.height; r->nfmt = t->b.format;
    cmd_begin();
    VkImageLayout was = vt->layout;
    vt_layout(vt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c;
    memset(&c, 0, sizeof c);
    c.imageSubresource.aspectMask = asp; c.imageSubresource.layerCount = 1; c.imageExtent.width = (uint32_t)vt->w; c.imageExtent.height = (uint32_t)vt->h; c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(R.cmd, vt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r->buf, 1, &c);
    if (was != VK_IMAGE_LAYOUT_UNDEFINED) vt_layout(vt, was);
    g_ndump++;
    return r->seq;
}
static void dump_idx_open(void) {
    if (g_dump_idx) return;
    char p[MAX_PATH + 32]; if (g_dump_n > 1) snprintf(p, sizeof p, "%s/index_%d.tsv", g_dump_dir, g_dump_frame); else snprintf(p, sizeof p, "%s/index.tsv", g_dump_dir);
    g_dump_idx = fopen(p, "w");
    if (g_dump_idx) fprintf(g_dump_idx, "pass\tkind\tdraws\tpass_w\tpass_h\tscaled\ttargets\tdumps\n");
}
static void dump_pass_begin(int w, int h) {
    if (!dump_active()) return;
    g_dp.n = 0; g_dp.w = w; g_dp.h = h; g_dp.rs = R.pass_rs; g_dp.ncol = R.ncol; g_dp.draws0 = (int)R.frame_draws;
    for (int i = 0; i < R.ncol; i++) g_dp.t[g_dp.n++] = R.col[i].tex;
    g_dp.t[g_dp.n++] = R.depth.tex;
}
static void dump_desc(char *s, size_t n, Tex *t, const char *role) {
    VTex *vt = t && !t->dead ? t->vk : NULL;
    size_t l = strlen(s);
    if (!t) return;
    snprintf(s + l, n - l, "%s%s:%dx%d/0x%x>%dx%d%s", l ? " " : "", role, t->b.width, t->b.height, t->b.format, vt ? vt->w : 0, vt ? vt->h : 0, vt && vt->rs ? "S" : "");
}
static void dump_pass_end(void) {
    if (!dump_active() || !g_dp.n) return;
    char tg[600] = "", dd[200] = "";
    dump_idx_open();
    for (int i = 0; i < g_dp.n; i++) {
        Tex *t = g_dp.t[i];
        char role[8]; snprintf(role, sizeof role, i < g_dp.ncol ? "c%d" : "d", i);
        dump_desc(tg, sizeof tg, t, role);
        if (dump_match(t)) { int q = dump_one(t); if (q >= 0) { size_t l = strlen(dd); snprintf(dd + l, sizeof dd - l, "%s%s=%d", l ? " " : "", role, q); } }
    }
    if (g_dump_idx) fprintf(g_dump_idx, "%d\tpass\t%d-%lld\t%d\t%d\t%d\t%s\t%s\tscissor %d %d,%d,%d,%d viewport %d %g,%g,%g,%g\n", g_dump_pass, g_dp.draws0, (long long)R.frame_draws, g_dp.w, g_dp.h, g_dp.rs, tg, dd,
                            R.have_scissor, R.scissor[0], R.scissor[1], R.scissor[2], R.scissor[3], R.have_viewport, (double)R.viewport[0], (double)R.viewport[1], (double)R.viewport[2], (double)R.viewport[3]);
    g_dump_pass++; g_dp.n = 0;
}
static void dump_tex_op(Tex *s, Tex *d, const char *what) {
    if (!dump_active()) return;
    char tg[600] = "", dd[64] = "";
    dump_idx_open();
    dump_desc(tg, sizeof tg, s, "src"); dump_desc(tg, sizeof tg, d, "dst");
    pass_end();
    if (dump_match(d)) { int q = dump_one(d); if (q >= 0) snprintf(dd, sizeof dd, "dst=%d", q); }
    if (g_dump_idx) fprintf(g_dump_idx, "%d\t%s\t%lld\t0\t0\t0\t%s\t%s\n", g_dump_pass, what, (long long)R.frame_draws, tg, dd);
    g_dump_pass++;
}
static void dump_flush(void) {                     /* at the dump frame's present: wait, write */
    if (!g_ndump && !g_dump_idx) return;
    pass_end();
    for (int i = 0; i < g_nsampled && g_ndump < g_dump_max; i++) dump_one(g_dsampled[i]);      /* TEST ONLY: WT_VK_DUMPTEXFMT */
    g_nsampled = 0;
    cmd_wait_all();
    for (int i = 0; i < g_ndump; i++) {
        DumpRec *r = &g_dumps[i];
        char p[MAX_PATH + 16]; snprintf(p, sizeof p, "%s/d%03d.raw", g_dump_dir, r->seq);
        FILE *f = fopen(p, "wb");
        if (f) { fwrite(r->mem.map, 1, (size_t)r->w * r->h * r->bpb, f); fclose(f); }
        if (g_dump_idx) fprintf(g_dump_idx, "#dump\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t0x%x\n", r->seq, r->w, r->h, r->bpb, r->vkfmt, r->gw, r->gh, r->nfmt);
        vkDestroyBuffer(V.device, r->buf, NULL); vmem_free(r->mem);
    }
    printf("nvn_vk_dump: TEST: frame %d: %d passes / copies listed, %d images written to %s\n", g_dump_frame, g_dump_pass, g_ndump, g_dump_dir);
    if (g_dump_idx) fclose(g_dump_idx);
    g_dump_idx = NULL; g_ndump = 0; g_dump_on = 0;
    if (--g_dump_n > 0) { g_dump_frame++; g_dump_pass = 0; g_dump_on = 1; }      /* WT_VK_DUMPN: the next frame too (shadow flicker) */
}
/* The window texture as a 24-bit BMP, the file save_bmp of the OpenGL path writes (row 0 of the texture is the top row). */
typedef struct { char path[MAX_PATH]; uint8_t *px; int w, h, bgr; } BmpJob;
static volatile LONG g_bmp_pending;
static DWORD WINAPI bmp_write_thread(LPVOID arg) {      /* [Recomps#1] encode and write one screenshot (save_bmp_vk) */
    BmpJob *j = arg;
    int w = j->w, h = j->h, bgr = j->bgr;
    {   /* TEST: WT_SHOT_SCALE=<k>: every k-th pixel of every k-th row (small pictures of many frames in a row) */
        static int k = -1;
        if (k < 0) k = getenv("WT_SHOT_SCALE") ? atoi(getenv("WT_SHOT_SCALE")) : 1;
        if (k > 1) {
            int w2 = w / k, h2 = h / k;
            for (int y = 0; y < h2; y++) for (int x = 0; x < w2; x++) memcpy(j->px + ((size_t)y * w2 + x) * 4, j->px + ((size_t)y * k * w + (size_t)x * k) * 4, 4);
            w = w2; h = h2;
        }
    }
    uint8_t head[54] = {'B', 'M'}, *rowb;
    uint32_t row = ((uint32_t)w * 3 + 3) & ~3u, size = 54 + row * (uint32_t)h, v;
    FILE *f = fopen(j->path, "wb");
    if (f) {
        memcpy(head + 2, &size, 4); v = 54; memcpy(head + 10, &v, 4); v = 40; memcpy(head + 14, &v, 4); memcpy(head + 18, &w, 4); memcpy(head + 22, &h, 4); head[26] = 1; head[28] = 24;
        fwrite(head, 1, 54, f);
        rowb = calloc(1, row);
        for (int y = h - 1; y >= 0; y--) {
            const uint8_t *s = j->px + (size_t)y * w * 4;
            for (int x = 0; x < w; x++) { rowb[x * 3] = s[x * 4 + (bgr ? 0 : 2)]; rowb[x * 3 + 1] = s[x * 4 + 1]; rowb[x * 3 + 2] = s[x * 4 + (bgr ? 2 : 0)]; }
            fwrite(rowb, 1, row, f);
        }
        free(rowb); fclose(f);
        printf("nvn_gl: saved %s (%dx%d)\n", j->path, w, h);      /* the front end's line, word for word: tests/ref/port_capture.py and the shot tools look for it */
    }
    free(j->px); free(j);
    InterlockedDecrement(&g_bmp_pending);
    return 0;
}
static void save_bmp_vk(const char *path, VTex *vt) {
    VMem mem;
    int w = vt->w, h = vt->h, bgr = vt->fmt == VK_FORMAT_B8G8R8A8_UNORM || vt->fmt == VK_FORMAT_B8G8R8A8_SRGB;
    if (vt->rs && getenv("WT_VK_SHOT_NATIVE") && atoi(getenv("WT_VK_SHOT_NATIVE"))) {      /* track O: the scaled image itself, texel for texel (the default below is the game's size, filtered up as the window shows it) */
        VMem m2;
        uint64_t size = (uint64_t)w * h * 4;
        VkBuffer buf = vbuf_new(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &m2);
        VkBufferImageCopy c;
        if (vt->bpb != 4 || vt->aspect != VK_IMAGE_ASPECT_COLOR_BIT) { vkDestroyBuffer(V.device, buf, NULL); vmem_free(m2); return; }
        pass_end(); cmd_begin();
        VkImageLayout was = vt->layout;
        vt_layout(vt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        memset(&c, 0, sizeof c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; c.imageSubresource.layerCount = 1; c.imageExtent.width = (uint32_t)w; c.imageExtent.height = (uint32_t)h; c.imageExtent.depth = 1;
        vkCmdCopyImageToBuffer(R.cmd, vt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &c);
        if (was != VK_IMAGE_LAYOUT_UNDEFINED) vt_layout(vt, was);
        cmd_wait_all();
        FILE *f = fopen(path, "wb");
        if (f) {
            uint8_t head[54] = {'B', 'M'};
            uint32_t row = ((uint32_t)w * 3 + 3) & ~3u, fsize = 54 + row * (uint32_t)h, v;
            uint8_t *rowb = calloc(1, row);
            memcpy(head + 2, &fsize, 4); v = 54; memcpy(head + 10, &v, 4); v = 40; memcpy(head + 14, &v, 4); memcpy(head + 18, &w, 4); memcpy(head + 22, &h, 4); head[26] = 1; head[28] = 24;
            fwrite(head, 1, 54, f);
            for (int y = h - 1; y >= 0; y--) {
                const uint8_t *s = (const uint8_t *)m2.map + (size_t)y * w * 4;
                for (int x = 0; x < w; x++) { rowb[x * 3] = s[x * 4 + (bgr ? 0 : 2)]; rowb[x * 3 + 1] = s[x * 4 + 1]; rowb[x * 3 + 2] = s[x * 4 + (bgr ? 2 : 0)]; }
                fwrite(rowb, 1, row, f);
            }
            free(rowb); fclose(f);
            printf("nvn_gl: saved %s (%dx%d)\n", path, w, h);
        }
        vkDestroyBuffer(V.device, buf, NULL); vmem_free(m2);
        return;
    }
    if (vt->rs) { w = vt->t->b.width; h = vt->t->b.height; }      /* track O: read_region takes the game's rectangle */
    if (vt->bpb != 4 || vt->aspect != VK_IMAGE_ASPECT_COLOR_BIT) { printf("nvn_vk: screenshot: the window texture's format %d is not an 8-bit RGBA one; not saved\n", (int)vt->fmt); return; }
    /* session 5: through read_region, the path of ReadTexels / CopyTextureToBuffer (so every screenshot exercises it) */
    int rr[6] = {0, 0, 0, w, h, 1};
    uint8_t *px = malloc((size_t)w * h * 4);
    (void)mem;
    if (!px || !read_region(vt->t, NULL, rr, px, 0, 0)) { free(px); return; }
    /* [Recomps#1] the BMP is encoded and written by a worker thread: on the render thread it took ~19 ms of the frame, so
     * every saved frame was a 38 ms frame in the statistics (finding 81). Only the read-back above stays here. */
    BmpJob *j = malloc(sizeof *j);
    if (!j) { free(px); return; }
    snprintf(j->path, sizeof j->path, "%s", path); j->px = px; j->w = w; j->h = h; j->bgr = bgr;
    InterlockedIncrement(&g_bmp_pending);
    HANDLE th = CreateThread(NULL, 0, bmp_write_thread, j, 0, NULL);
    if (th) CloseHandle(th); else bmp_write_thread(j);
}
static VkSemaphore g_sem[8][2];
static VkSemaphore g_sem_img[16];                  /* session 11: the "rendering finished" semaphore, one per swapchain image */
static int g_isem;
/* Session 11, the PROGRESS BAR: our own overlay, drawn over the swapchain image after the blit of the game's picture (never
 * into the game's textures, so pictures saved by WT_SHOT* do not have it). A bar at the bottom of the window:
 *   - while the loading barrier holds a loading screen: the same picture is presented again about ten times a second with
 *     the bar growing (jobs done of jobs queued when the hold began), so the screen is not a still picture;
 *   - while the container store is read from data.arc (first start) and while the preparation runs: a thinner bar on every
 *     presented frame, NOT near a fight.
 * WT_VK_PROGRESS=0 turns it off. The image: 8x8, two layers (bar colour, track colour), cleared once; drawn by two blits.
 * The first-start screen (screen = 1) is pcmenu.c's draw_prep, copied over the frame by pcm_vk_draw: nothing is drawn here. */
