/*
 * CerezaPC Vulkan Engine — Render Pass & Dynamic Rendering Subsystem
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

/* ---------------------------------------------------------------- passes */
static int target_level(const TargetRef *r) { return (r->view.set & 0x81) == 0x81 ? r->view.lvl0 : 0; }
static VkImageView target_view(const TargetRef *r, VTex *vt) {
    EView e;
    eview_of(r->tex, vt, &r->view, &e);
    memset(e.swz, 0, 4); e.nlvl = 1; e.nlay = 1; e.format = r->tex->b.format; e.target = 1; e.dsmode = 0;
    if ((r->view.set & 0x84) == 0x84 && r->view.format) e.format = r->view.format;
    return vt_view(vt, &e, -1, 1);
}
static void fl_pass(int w, int h, int fmt, int win, int ncol, int depth);      /* nvn_vk_flash.c (session 13) */
static void fg_draw(VStage *fs);                  /* [witchtime] nvn_vk_fg.c (issue 119) */
static void fsr_draw(VStage *fs); static void fsr_mv_streams(int from_cb, VStage *vs); static void fsr_present(void); static void fsr_shutdown(void);      /* [witchtime] nvn_vk_fsr.c (issue 118) */
static VkImageView fsr_dither_view(int s, unsigned u, Tex *t, VTex *vt, const View *view); static VkImageView fsr_up_view(int s, Tex *t, VTex *vt, const View *view);
static int g_vk_test;                              /* session 13, TEST ONLY: WT_VK_TEST (see the dynamic state) */
static int g_dp_potential;                         /* [witchtime] issues 132, 133: draw_prepare for an indirect draw whose count or records the GPU decides */
static int g_dp_fs_stores;                         /* [witchtime] issue 147: the draw just prepared has a fragment stage that stores into images */
static int pass_begin(void) {
    VkRenderingAttachmentInfo ca[8], da;
    VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO};
    int w = 0, h = 0;
    if (R.in_pass) return 1;
    if (g_split < 0) { const char *e = getenv("WT_VK_SPLIT"); g_split = e ? atoi(e) : VK_SPLIT_DEFAULT; }
    if (g_split > 0 && R.recording && g_cmd_draws >= g_split) { cmd_submit(NULL, NULL); g_splits++; }      /* round 16: the GPU starts on what is recorded so far (a pass has just ended: nothing is cut in two) */
    cmd_begin();
    R.pass_rs = 0;
    memset(ca, 0, sizeof ca); memset(&da, 0, sizeof da);
    for (int i = 0; i < R.ncol; i++) {
        Tex *t = R.col[i].tex;
        ca[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO; ca[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; ca[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (!t || t->dead) continue;
        VTex *vt = vt_get(t);
        if (vt->aspect != VK_IMAGE_ASPECT_COLOR_BIT) { nvn_vk_missing("a depth format bound as colour target"); continue; }
        t->gpu_written = 1; vt->drawn = 1;
        vt_layout(vt, vt->feedback ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        ca[i].imageView = target_view(&R.col[i], vt); ca[i].imageLayout = vt->layout;
        if (!w) { w = lvl_(vt->w, target_level(&R.col[i])); h = lvl_(vt->h, target_level(&R.col[i])); if (vt->rs) { R.pass_rs = 1; R.pass_sx = vt->sx; R.pass_sy = vt->sy; } }
    }
    if (R.depth.tex && !R.depth.tex->dead) {
        VTex *vt = vt_get(R.depth.tex);
        R.depth.tex->gpu_written = 1;
        if (vt->aspect == VK_IMAGE_ASPECT_COLOR_BIT) nvn_vk_missing("a colour format bound as depth target");
        else if (RS_ON && rs_ui_native() && vt->rs && !R.pass_rs && w && (lvl_(vt->w, target_level(&R.depth)) != w || lvl_(vt->h, target_level(&R.depth)) != h)) g_rs_mixed++;      /* session 9 (WT_VK_UI_NATIVE): an unscaled colour target with a scaled depth target: the pass runs WITHOUT depth (counted, reported at exit); PR #8 review: != (not <), above 1.0 the scaled depth is LARGER than the colour */
        else {
            vt_layout(vt, vt->feedback ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO; da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            da.imageView = target_view(&R.depth, vt); da.imageLayout = vt->layout;
            if (vt->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ri.pDepthAttachment = &da;
            if (vt->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ri.pStencilAttachment = &da;
            if (!w) { w = lvl_(vt->w, target_level(&R.depth)); h = lvl_(vt->h, target_level(&R.depth)); if (vt->rs) { R.pass_rs = 1; R.pass_sx = vt->sx; R.pass_sy = vt->sy; } }
        }
    }
    if (w && rs_render_scale() != rs_scale()) {      /* [witchtime] issue 118: attachments of the two scales in one pass (none known): the area all of them hold, counted */
        int mw = w, mh = h, cls = -1, mixed = 0;
        for (int i = 0; i <= R.ncol; i++) {
            TargetRef *r = i < R.ncol ? &R.col[i] : &R.depth;
            if (i < R.ncol ? !ca[i].imageView : !(ri.pDepthAttachment || ri.pStencilAttachment)) continue;
            VTex *v = r->tex->vk;
            int lw = lvl_(v->w, target_level(r)), lh = lvl_(v->h, target_level(r));
            if (lw < mw) mw = lw; if (lh < mh) mh = lh;
            if (v->rs) { if (cls < 0) cls = v->post; else if (cls != v->post) mixed = 1; }      /* by class: the smaller one may come first */
        }
        if (mixed) {
            if (g_rs_twoscale++ == 0) printf("nvn_vk_scale: a pass has attachments of both scales (colour %dx%d format 0x%x, depth %dx%d): drawn in %dx%d\n", R.ncol && R.col[0].tex ? R.col[0].tex->b.width : 0,
                                             R.ncol && R.col[0].tex ? R.col[0].tex->b.height : 0, R.ncol && R.col[0].tex ? (int)R.col[0].tex->b.format : 0, R.depth.tex ? R.depth.tex->b.width : 0, R.depth.tex ? R.depth.tex->b.height : 0, mw, mh);
            w = mw; h = mh;
        }
    }
    if (!w && !R.have_targets && R.null_w > 0 && R.null_h > 0) { w = R.null_w; h = R.null_h; }      /* [witchtime] no attachments (draw_prepare) */
    if (!w) return 0;
    {   /* [Recomps#1] WT_VK_PASSLOG=1: every distinct pass layout once (game sizes, image sizes, scaled or not, formats) */
        static int on = -1, n;
        static uint64_t seen[256];
        if (on < 0) on = getenv("WT_VK_PASSLOG") && atoi(getenv("WT_VK_PASSLOG"));
        if (on && n < 256) {
            Tex *c0 = R.ncol ? R.col[0].tex : NULL, *d0 = R.depth.tex;
            VTex *vc = c0 && !c0->dead ? vt_get(c0) : NULL, *vd = d0 && !d0->dead ? vt_get(d0) : NULL;
            uint64_t key = ((uint64_t)(c0 ? c0->b.width : 0) << 48) ^ ((uint64_t)(c0 ? c0->b.height : 0) << 32) ^ ((uint64_t)(d0 ? d0->b.width : 0) << 16) ^ (uint64_t)(d0 ? d0->b.height : 0)
                         ^ ((uint64_t)(vc && vc->rs) << 63) ^ ((uint64_t)(vd && vd->rs) << 62) ^ ((uint64_t)R.ncol << 58) ^ ((uint64_t)(c0 ? c0->b.format : 0) * 0x9E3779B97F4A7C15ull);
            int i;
            for (i = 0; i < n && seen[i] != key; i++) ;
            if (i == n) {
                seen[n++] = key;
                printf("nvn_vk_pass: %d colour: %dx%d fmt 0x%x levels %d image %dx%d %s | depth: %dx%d fmt 0x%x image %dx%d %s | render area %dx%d%s\n", R.ncol,
                       c0 ? c0->b.width : 0, c0 ? c0->b.height : 0, c0 ? c0->b.format : 0, c0 ? c0->b.levels : 0, vc ? vc->w : 0, vc ? vc->h : 0, vc ? (vc->rs ? "SCALED" : "native") : "-",
                       d0 ? d0->b.width : 0, d0 ? d0->b.height : 0, d0 ? d0->b.format : 0, vd ? vd->w : 0, vd ? vd->h : 0, vd ? (vd->rs ? "SCALED" : "native") : "-", w, h,
                       ri.pDepthAttachment || ri.pStencilAttachment ? "" : " (no depth attachment)");
            }
        }
    }
    { Tex *c0 = R.ncol ? R.col[0].tex : NULL; fl_pass(w, h, c0 ? (int)c0->b.format : 0, c0 && wintex_is(c0), R.ncol, ri.pDepthAttachment != NULL); }      /* session 13: the flash detector's pass list */
    {   /* session 9, WT_VK_UILOG=<n>: every pass begun in the n-th battle frame ("nvn_vk_ui:" lines): its targets, whether the
         * colour target is a texture of the window, and the draws of the frame so far (the next line's number minus this one = its draws) */
        static int uil = -2, np;
        if (uil == -2) uil = getenv("WT_VK_UILOG") ? atoi(getenv("WT_VK_UILOG")) : -1;
        if (uil > 0 && g_battle_frames == uil) {
            Tex *c0 = R.ncol ? R.col[0].tex : NULL, *dt = R.depth.tex && !R.depth.tex->dead ? R.depth.tex : NULL;
            printf("nvn_vk_ui: pass %d: %d colour, first %dx%d format 0x%x level %d%s%s | depth %dx%d format 0x%x%s | image size of the pass %dx%d | %lld draws so far, %lld dispatches so far\n", np++, R.ncol,
                   c0 ? c0->b.width : 0, c0 ? c0->b.height : 0, c0 ? (int)c0->b.format : 0, c0 ? target_level(&R.col[0]) : 0, c0 && wintex_is(c0) ? " WINDOW TEXTURE" : "", c0 && c0->vk && ((VTex *)c0->vk)->rs ? " (scaled)" : "",
                   dt ? dt->b.width : 0, dt ? dt->b.height : 0, dt ? (int)dt->b.format : 0, dt && dt->vk && ((VTex *)dt->vk)->rs ? " (scaled)" : "", w, h, (long long)R.frame_draws, (long long)R.dispatches);
        }
    }
    {   /* WT_VK_RTLOG=1 (track O, resolution scale survey): every distinct render-target size a pass is begun with, with
         * the colour / depth formats and how many passes used it (printed at exit: "nvn_vk_rt:" lines) */
        static int on = -1;
        if (on < 0) on = getenv("WT_VK_RTLOG") && atoi(getenv("WT_VK_RTLOG"));
        if (on) {
            int cf = R.ncol && R.col[0].tex ? (int)R.col[0].tex->b.format : 0, df = R.depth.tex ? (int)R.depth.tex->b.format : 0, lv = R.ncol && R.col[0].tex ? target_level(&R.col[0]) : R.depth.tex ? target_level(&R.depth) : 0, i;
            for (i = 0; i < g_rtlog_n; i++) if (g_rtlog[i].w == w && g_rtlog[i].h == h && g_rtlog[i].ncol == R.ncol && g_rtlog[i].cf == cf && g_rtlog[i].df == df && g_rtlog[i].lv == lv) break;
            if (i == g_rtlog_n && g_rtlog_n < 256) { g_rtlog[i].w = w; g_rtlog[i].h = h; g_rtlog[i].ncol = R.ncol; g_rtlog[i].cf = cf; g_rtlog[i].df = df; g_rtlog[i].lv = lv; g_rtlog[i].first = nvn_front_frame_next(); g_rtlog_n++; }
            if (i < 256) { g_rtlog[i].n++; if (g_in_fight) g_rtlog[i].fight++; }
        }
    }
    cmd_begin();                                   /* vt_get may have submitted (ring wrap) */
    ri.renderArea.extent.width = (uint32_t)w; ri.renderArea.extent.height = (uint32_t)h; ri.layerCount = 1; ri.colorAttachmentCount = (uint32_t)R.ncol; ri.pColorAttachments = ca;
    if (g_pt_on > 0) { Tex *c0 = R.ncol ? R.col[0].tex : NULL; pt_mark(w, h, R.ncol, c0 ? (int)c0->b.format : 0, ri.pDepthAttachment != NULL, c0 && wintex_is(c0), 0); }
    vkCmdBeginRendering(R.cmd, &ri);
    R.in_pass = 1; R.pass_w = w; R.pass_h = h;
    if (g_dump_on) dump_pass_begin(w, h);
    oq_begin();                                           /* [Recomps#1] SAMPLES_PASSED counter running */
    return 1;
}

