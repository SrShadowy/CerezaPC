/*
 * CerezaPC Vulkan Engine — Command Buffer Replay Tracing & Polling
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

/* ---------------------------------------------------------------- replay */
/* Round 17, TEST ONLY (nvn_dt.h, WT_DRAWTAG=1 with WT_SHOT_FIGHT): the draws of the tagged game frame. "DT vk" = the
 * same line the OpenGL back end prints (command data, hashes of guest memory); "DTV" = what THIS back end bound: the hash
 * of the bytes in the Vulkan buffer at the bound offset when the draw was recorded (ring = the stream ring's copy; cb = a
 * compute buffer, whose content at that moment is not what the GPU will read), and the state values set for the draw. */
#include "nvn_dt.h"
int nvn_front_draw_tag(void); int nvn_front_draw_tag_next(void); void nvn_front_draw_tag_clear(void);      /* nvn_gl.c */
static uint64_t g_dt_voff[16];
static VkBuffer g_dt_vb[16];
static void *dt_host(uint64_t a) { return P(a); }
static const uint8_t *dt_map(VkBuffer b) { if (b == R.ring) return R.ring_mem.map; for (int i = 0; i < CB_N; i++) if (g_cb[i].state && g_cb[i].buf == b) return g_cb[i].mem.map; return NULL; }
static void dt_vk(int fight, int idx, int ok, const Cmd *m, int indexed, const BufRef *ib) {
    const uint64_t *a = m->a;
    unsigned t = (unsigned)a[1] < 3 ? (unsigned)a[1] : 1;
    if (indexed) dt_line("vk", fight, idx, ok, (unsigned)a[0], (int)t, (int)a[2], a[3], (long long)(int32_t)a[4], (unsigned)a[5], (unsigned)a[6], R.prog, R.nattr, R.vattr, R.vbuf, (const uint32_t *)R.vstream, R.ubo, R.ssbo, dt_host);
    else dt_line("vk", fight, idx, ok, (unsigned)a[0], -1, (int)a[2], 0, (long long)a[1], (unsigned)a[3], (unsigned)a[4], R.prog, R.nattr, R.vattr, R.vbuf, (const uint32_t *)R.vstream, R.ubo, R.ssbo, dt_host);
    printf("DTV %d %d", fight, idx);
    if (indexed && ib) {
        const uint8_t *map = dt_map(ib->buf);
        printf(" ib_bound=%s@%llu:%016llx", ib->buf == R.ring ? "ring" : "cb", (unsigned long long)ib->off, (unsigned long long)(map ? dt_fnv(map + ib->off, (size_t)ib->size) : 0));
    }
    if (ok) for (int i = 0; i < 16; i++) {
        if (g_dt_voff[i] == ~0ull) continue;
        const uint8_t *map = dt_map(g_dt_vb[i]);
        printf(" s%d_bound=%s@%llu:%016llx", i, g_dt_vb[i] == R.ring ? "ring" : "cb", (unsigned long long)g_dt_voff[i], (unsigned long long)(map ? dt_fnv(map + g_dt_voff[i], (size_t)R.vbuf[i].size) : 0));
    }
    printf(" | vkfmt");
    for (int i = 0; i < 16 && i < R.nattr; i++) if (R.vattr[i] & 0xff) {
        VkFormat f = vertex_vkfmt((int)(R.vattr[i] & 0xff));
        VkFormatProperties fp; memset(&fp, 0, sizeof fp);
        if (f) vkGetPhysicalDeviceFormatProperties(V.gpu, f, &fp);
        printf(" %d:%d%s", i, (int)f, (fp.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) ? "" : "(NOT a vertex format on this GPU)");
    }
    printf(" | ds=%llx poly=%u,%u,%u,%u polyoff=%g,%g,%g viewport=%g,%g,%g,%g(%d) scissor=%d,%d,%d,%d(%d) drange=%g,%g dclamp=%d restart=%d discard=%d pass=%dx%d ncol=%d depth=%d chanmask=%x blend_on=%x ring_gen=%u\n",
           (unsigned long long)R.ds, R.poly[0], R.poly[1], R.poly[2], R.poly[3], R.polyoff[0], R.polyoff[1], R.polyoff[2], R.viewport[0], R.viewport[1], R.viewport[2], R.viewport[3], R.have_viewport,
           R.scissor[0], R.scissor[1], R.scissor[2], R.scissor[3], R.have_scissor, R.drange[0], R.drange[1], R.depth_clamp, R.restart, R.rast_discard, R.pass_w, R.pass_h, R.ncol, R.depth.tex != NULL, R.chanmask, R.blend_on, R.gen);
}
/* [Recomps#1] TEST ONLY (shadow flicker): WT_VK_SHLOG=<from>,<to>: in presented frames from..to, every draw whose depth
 * target is Bayonetta 2's shadow map (1024x2048, no colour target) as an "SHL" line, recorded or not, with its state, and
 * every sampling of a 1024x2048 texture as an "SHS" line (at most 6 per frame). */
static int g_shl_from = -2, g_shl_to;
static int shlog_on(void) {
    if (g_shl_from == -2) { const char *e = getenv("WT_VK_SHLOG"); g_shl_from = -1; if (e) sscanf(e, "%d,%d", &g_shl_from, &g_shl_to); }
    long long f = nvn_front_frame_next();
    return g_shl_from >= 0 && f >= g_shl_from && f <= g_shl_to;
}
static void shlog_draw(int ok, const Cmd *m, int indexed) {
    Tex *d = R.depth.tex;
    if (!d || d->dead || d->b.width != 1024 || d->b.height != 2048 || R.ncol || !shlog_on()) return;
    const uint64_t *a = m->a;
    printf("SHL %lld ok=%d %s prim=%u count=%d inst=%d vs=#%d fs=#%d targets=%d off=%d ds=%llx poly=%u,%u,%u,%u polyoff=%g,%g,%g vp=%g,%g,%g,%g(%d) sc=%d,%d,%d,%d(%d) drange=%g,%g clamp=%d dtex=%p\n",
           nvn_front_frame_next(), ok, indexed ? "elements" : "arrays", (unsigned)a[0], indexed ? (int)a[2] : (int)a[2], indexed ? (int)a[6] : (int)a[4],
           R.prog[0] ? R.prog[0]->serial : -1, R.prog[1] ? R.prog[1]->serial : -1, R.have_targets, R.render_off, (unsigned long long)R.ds, R.poly[0], R.poly[1], R.poly[2], R.poly[3],
           R.polyoff[0], R.polyoff[1], R.polyoff[2], R.viewport[0], R.viewport[1], R.viewport[2], R.viewport[3], R.have_viewport,
           R.scissor[0], R.scissor[1], R.scissor[2], R.scissor[3], R.have_scissor, R.drange[0], R.drange[1], R.depth_clamp, (void *)d);
    const Range *u = &R.ubo[0][10];                    /* constant buffer 13 of the vertex stage: c13[0] = the fragment stage's range, c13[4..19] = the light matrix */
    if (u->addr && u->size >= 80) {
        const float *c = (const float *)P(u->addr);
        {   /* WT_VK_SHWATCH=<frame>: from that frame on, the hardware write-watch (watch.c) is armed once on this draw's light
             * matrix row (c13[4..5]): the game reuses the slot a few frames later and the report names the guest code that writes it */
            static int wf = -2;
            if (wf == -2) wf = getenv("WT_VK_SHWATCH") ? atoi(getenv("WT_VK_SHWATCH")) : -1;
            if (wf >= 0 && nvn_front_frame_next() >= wf) {
                if (getenv("WT_VK_SHWATCH_PAT")) {      /* "<f> <f> ...[@index]": the reads of a game value instead (shadow parameters) */
                    float pat[16]; int n = 0, at = 0; const char *q = getenv("WT_VK_SHWATCH_PAT"), *atp = strchr(q, '@');
                    while (n < 16 && *q && *q != '@') { char *e2; pat[n] = strtof(q, &e2); if (e2 == q) break; n++; q = e2; while (*q == ' ' || *q == ',') q++; }
                    int which = 0; if (atp) { at = atoi(atp + 1); const char *hp = strchr(atp, '#'); if (hp) which = atoi(hp + 1); }      /* "...@<index>#<match>" */
                    void watch_find_and_arm(const float *pat, int n, int at, int which); watch_find_and_arm(pat, n, at, which);
                } else { void watch_arm_at(uint64_t addr, int len); watch_arm_at(u->addr + 16, 8); }
                wf = -1;
            }
        }
        printf("SHC %lld ubo13=%llx+%llu c0=%g m=", nvn_front_frame_next(), (unsigned long long)u->addr, (unsigned long long)u->size, c[0]);
        for (int k = 4; k < 20; k++) printf("%s%.5g", k > 4 ? "," : "", c[k]);
        const Range *b = &R.ubo[0][2];                 /* constant buffer 5: the bone matrices (3 x 4 floats each); bone 0's translation in light clip space */
        if (b->addr && b->size >= 48) {
            const float *t = (const float *)P(b->addr);
            float X = t[3], Y = t[7], Z = t[11], cx = c[4] * X + c[5] * Y + c[6] * Z + c[7], cy = c[8] * X + c[9] * Y + c[10] * Z + c[11], cz = c[12] * X + c[13] * Y + c[14] * Z + c[15];
            printf(" bone0=%.4g,%.4g,%.4g clip=%.3f,%.3f,%.3f ubo5=%llx", X, Y, Z, cx, cy, cz, (unsigned long long)b->addr);
            {   /* WT_VK_SHMGR=<hex address>: 8 floats of the game's shadow manager there (finding 118: the frustum ratios at +0x824) */
                static uint64_t mg[2] = {1, 0};
                if (mg[0] == 1) { const char *e = getenv("WT_VK_SHMGR"), *c2 = e ? strchr(e, ',') : NULL; mg[0] = e ? strtoull(e, NULL, 16) : 0; mg[1] = c2 ? strtoull(c2 + 1, NULL, 16) : 0; }
                for (int k = 0; k < 2; k++) if (mg[k]) { const float *f = (const float *)(uintptr_t)mg[k]; printf(" mgr%d=%g,%g,%g,%g,%g,%g,%g,%g", k, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]); }
            }
        }
        printf("\n");
    }
}
/* [Recomps#1] finding 118: after a copy or downsample INTO a pitch-linear texture (flag 0x10), its level 0 goes to a host
 * buffer in the command buffer being recorded; lr_land (at the slot's fence) writes it into the texture's guest memory, row by
 * row at the texture's stride. See the comment above lr_land. */
static void lr_record(Tex *d) {
    static int mode = -1, said;
    if (mode < 0) { const char *e = getenv("WT_VK_LINREAD"); mode = e ? atoi(e) : VK_LINREAD_DEFAULT; printf("nvn_vk: texels the game reads on the CPU (pitch-linear copy targets): %s (WT_VK_LINREAD=%d)\n", mode == 1 ? "read back without waiting" : mode == 2 ? "read back, waiting for the GPU (test)" : "NOT read back", mode); }
    if (!mode || !d || d->dead || !(d->b.flags & 0x10) || !d->mem || d->b.width <= 0 || d->b.height <= 0 || (d->b.target != 1 && d->b.target != 7)) return;
    VTex *vt = vt_get(d);
    int w = d->b.width, h = d->b.height, bpb = vt->bpb;
    int64_t stride = d->b.stride >= (int64_t)w * bpb ? d->b.stride : (int64_t)w * bpb;
    if (vt->aspect != VK_IMAGE_ASPECT_COLOR_BIT || vt->decode || vt->expand || vt->samples > 1 || vt->bw != 1 || vt->bh != 1 || vt->layers != 1 || stride % bpb ||
        (vt->rs && !fmt_supported(vt->fmt, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT))) { if (g_lr_skipped++ < 4) printf("nvn_vk: pitch-linear copy target %dx%d format 0x%x not read back (kind of image)\n", w, h, d->b.format); return; }
    if (said++ < 4) printf("nvn_vk: pitch-linear copy target %dx%d format 0x%x stride %lld%s: read back into the game's memory\n", w, h, d->b.format, (long long)stride, vt->rs ? " (scaled image, reduced to the game's size)" : "");
    if (mode == 2) { int r[6] = {0, 0, 0, w, h, 1}; read_region(d, NULL, r, d->mem, stride, 0); g_lr_recorded++; g_lr_landed++; R.gen++; return; }
    pass_end(); cmd_begin();
    if (g_lr_nev[R.cur] == LR_MAX) { g_lr_full++; return; }
    uint64_t size = (uint64_t)stride * (uint64_t)(h - 1) + (uint64_t)w * (uint64_t)bpb;
    LrEv *e = &g_lr_ev[R.cur][g_lr_nev[R.cur]];
    int k;
    for (k = 0; k < g_lr_nfree && g_lr_free[k].size != size; k++) ;
    if (k < g_lr_nfree) { e->buf = g_lr_free[k].buf; e->mem = g_lr_free[k].mem; g_lr_free[k] = g_lr_free[--g_lr_nfree]; }
    else e->buf = vbuf_new(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &e->mem);
    e->t = d; e->dst = (uint8_t *)d->mem; e->size = size; e->w = w; e->h = h; e->bpb = bpb; e->stride = stride;
    VkBufferImageCopy c;
    memset(&c, 0, sizeof c);
    c.bufferRowLength = (uint32_t)(stride / bpb);
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; c.imageSubresource.layerCount = 1;
    c.imageExtent.width = (uint32_t)w; c.imageExtent.height = (uint32_t)h; c.imageExtent.depth = 1;
    VkImageLayout was = vt->layout;
    vt_layout(vt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (vt->rs) {                                  /* track O: the game's memory holds the game's size: the scaled image is reduced to it first (as read_region) */
        VTex *tmp = rs_temp(vt, w, h);
        VkImageBlit b;
        memset(&b, 0, sizeof b);
        b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
        b.srcOffsets[1].x = vt->w; b.srcOffsets[1].y = vt->h; b.srcOffsets[1].z = 1;
        b.dstOffsets[1].x = w; b.dstOffsets[1].y = h; b.dstOffsets[1].z = 1;
        vt_layout(tmp, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdBlitImage(R.cmd, vt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tmp->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, rs_filter(vt));
        vt_layout(tmp, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(R.cmd, tmp->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, e->buf, 1, &c);
    } else
        vkCmdCopyImageToBuffer(R.cmd, vt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, e->buf, 1, &c);
    {   /* the copy's writes made visible to the host: a fence alone does not (Vulkan specification, "Fences") */
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(R.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    }
    if (was != VK_IMAGE_LAYOUT_UNDEFINED) vt_layout(vt, was);
    g_lr_nev[R.cur]++; g_lr_recorded++;
}
static void replay(uint64_t handle, int depth);
/* [Recomps#1] finding 138: submissions that have finished are seen (landed, R.done) during a long replay too, every
 * 256 commands: the game's fence waits are answered on its own thread from R.done (nvn_vk_sync_done). Without it R.done moved
 * only between jobs (oq_poll), so a fence that finished during a 4-7 ms replay looked unfinished until the replay's end. */
static void sync_ran(SyncObj *o);
static int g_poll_ops, g_fastsync_vk = -1;
static LONG64 g_sp_calls, g_sp_landed, g_sp_tk;      /* "nvn_vk_ring:" line */
static void slot_poll(void) {
    LONG64 t0 = tk();
    g_sp_calls++;
    for (;;) {
        Slot *o = NULL;
        for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && (!o || R.slot[i].serial < o->serial)) o = &R.slot[i];
        if (!o || vkGetFenceStatus(V.device, o->fence) != VK_SUCCESS) break;
        slot_wait(o); g_sp_landed++;
    }
    if (g_ngcp) { int n0 = g_ngcp; gcp_settle_done(); if (g_ngcp != n0) nvn_front_done_moved(); }      /* [witchtime] a fence waited for on the game's thread (nvn_vk_sync_done) */
    g_sp_tk += tk() - t0;
}
static volatile LONG64 g_sd_n[2];                 /* fences answered as finished here; of those, with buffers live or kept or GPU copies in flight */
int nvn_vk_sync_done(const SyncObj *o) {          /* any thread: the fence's submission and all before it have finished and landed */
    uint64_t want = (uint64_t)(uintptr_t)*(void *volatile *)&o->s;
    if (!want) return 0;
    /* [witchtime] Any buffer in flight or kept used to send the wait to the job, which runs after the batch being replayed:
     * with compute in every frame the game stood at its fence until the NEXT frame's replay had ended, and only then
     * finished and sent the frame after it (an Adreno 740, a Shibuya street: 12.5 ms of replay + 6 ms of the game, in
     * turns: 54 fps; like this 59). What the fence's own frame left behind still does:
     *   - pending buffers are the batch before's, written at or before this fence: not in guest memory yet;
     *   - a GPU copy whose writer is at or before this fence has not settled (slot_poll settles them during a replay).
     * Live buffers belong to the batch being replayed, which was submitted after a fence that has run; kept ones are
     * landed when they are needed, by no fence (the job did not land them either when the fence had finished). */
    static int job = -1; if (job < 0) job = getenv("WT_VK_SYNCJOB") != NULL;      /* TEST: as before, anything live, kept or in flight sends the wait to the job */
    int busy = *(volatile int *)&g_cb_live || *(volatile int *)&g_cb_nkept || *(volatile int *)&g_ngcp;
    if (job && busy) return 0;
    if (*(volatile int *)&g_cb_pending) return 0;
    if (*(volatile int *)&g_ngcp && *(volatile uint64_t *)&g_gcp_min <= want - 1) return 0;
    int done = want - 1 <= *(volatile uint64_t *)&R.done;
    if (done) { InterlockedIncrement64(&g_sd_n[0]); if (busy) InterlockedIncrement64(&g_sd_n[1]); }
    MemoryBarrier();                               /* what the game reads next was landed before R.done moved */
    return done;
}
/* [witchtime] issue 147: below a scale of 1.0 a scaled pass has fewer pixels than the game's. fs5548 (the 1/2 min/max depth
 * level) and fs1693 (a half-size colour) store into images kept at the game's size, each at the game pixel its fragment
 * rounds to, so whole columns and rows are never stored: every fifth one at 0.8, a fixed grid of zeros that the tile light
 * culling (fs2263) and a blur chain read. Such a draw runs once more in a pass without attachments as large as its viewport,
 * in the game's pixels (mx_fcs 1): every texel gets its store; its colour outputs go nowhere, the first draw wrote them.
 * Not for a stage that writes buffers too; a sample counter running is paused for it. WT_VK_STOREFULL=0: off. */
static TargetRef g_sf_col[8], g_sf_dep;
static int g_sf_ncol, g_sf_have, g_sf_oq, g_sf_on = -1;
static LONG64 g_sf_draws;
static int rs_store_low(void) {
    if (!g_dp_fs_stores || !RS_ON || !R.in_pass || !R.pass_rs || (R.pass_sx >= 1.0f && R.pass_sy >= 1.0f)) return 0;
    if (g_sf_on < 0) g_sf_on = !(getenv("WT_VK_STOREFULL") && !atoi(getenv("WT_VK_STOREFULL")));
    if (!g_sf_on) return 0;
    pass_end();
    memcpy(g_sf_col, R.col, sizeof g_sf_col); g_sf_dep = R.depth; g_sf_ncol = R.ncol; g_sf_have = R.have_targets;
    memset(R.col, 0, sizeof R.col); memset(&R.depth, 0, sizeof R.depth); R.ncol = 0; R.have_targets = 0; R.dyn_dirty = 1;
    g_sf_oq = g_oq_on; g_oq_on = 0;
    return 1;
}
static void rs_store_done(int drawn) {             /* the targets of the game's pass again; its next draw begins it anew */
    pass_end();
    memcpy(R.col, g_sf_col, sizeof R.col); R.depth = g_sf_dep; R.ncol = g_sf_ncol; R.have_targets = g_sf_have; R.dyn_dirty = 1;
    g_oq_on = g_sf_oq;
    g_sf_draws += drawn;
}
