/*
 * CerezaPC Vulkan Engine — Draw State, Descriptors & Dynamic State Setup
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vulkan/vulkan.h>

/* ---------------------------------------------------------------- draws */
static VkDescriptorSet set_alloc(VkDescriptorSetLayout layout) {
    Slot *s = &R.slot[R.cur];
    VkDescriptorSet set;
    for (;;) {
        if (s->ipool < s->npool) {
            VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = s->pool[s->ipool]; ai.descriptorSetCount = 1; ai.pSetLayouts = &layout;
            VkResult r = vkAllocateDescriptorSets(V.device, &ai, &set);
            if (r == VK_SUCCESS) { R.sets++; return set; }
            if (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL) vk_fatal("vkAllocateDescriptorSets", r);
            s->ipool++;
            continue;
        }
        if (s->npool == 16) vkd_fail("more than 16 descriptor pools in one command buffer");
        VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32768}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32768}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16384}};
        VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 8192; pi.poolSizeCount = 3; pi.pPoolSizes = ps;
        VKC(vkCreateDescriptorPool(V.device, &pi, NULL, &s->pool[s->npool++]));
    }
}
/* [Recomps#1] finding 145 (cut C of finding 142): set 0's buffers (a draw's 5-10 storage buffers in the universal layout: 66
 * bindings, more than a device must allow to push) are written through an update template per list of bindings (the buffers
 * a stage pair declares, in draw_prepare's order: 39 lists in the fight) instead of one VkWriteDescriptorSet per buffer for
 * vkUpdateDescriptorSets: the descriptor step 10 % cheaper a draw at 120 fps. WT_VK_SETTMPL=0: vkUpdateDescriptorSets as
 * before. (Allocating set 0 64 at a time was measured too: the allocation 36 % cheaper, the update and the binds after it
 * as much dearer, the sets no longer warm in the cache: not kept.) */
#define UT_N 1024
static struct { VkDescriptorSetLayout dl; uint64_t a, b; VkDescriptorUpdateTemplate t; } g_ut[UT_N];
static int g_ut_on = -1, g_ut_n;
static VkDescriptorUpdateTemplate set0_template(VkDescriptorSetLayout dl, const VStage *vs, const VStage *fs) {
    if (g_ut_on < 0) g_ut_on = !(getenv("WT_VK_SETTMPL") && !atoi(getenv("WT_VK_SETTMPL")));
    if (!g_ut_on || !nvn_vk_cutc_live()) return VK_NULL_HANDLE;
    uint64_t a = (uint64_t)(vs->cbufs & 0x3fffe) | (uint64_t)(vs->ssbos & 0xffff) << 32, b = fs ? (uint64_t)(fs->cbufs & 0x3fffe) | (uint64_t)(fs->ssbos & 0xffff) << 32 | 1ull << 63 : 0;
    unsigned h = (unsigned)(((a * 0x9E3779B97F4A7C15ull) ^ (b * 0xC2B2AE3D27D4EB4Full) ^ (uint64_t)(uintptr_t)dl) >> 40) & (UT_N - 1);
    for (int probe = 0; probe < 32; probe++, h = (h + 1) & (UT_N - 1)) {
        if (g_ut[h].t && g_ut[h].dl == dl && g_ut[h].a == a && g_ut[h].b == b) return g_ut[h].t;
        if (g_ut[h].t) continue;
        VkDescriptorUpdateTemplateEntry e[68];
        uint32_t ne = 0;
        for (int s = 0; s < (fs ? 2 : 1); s++) {
            const VStage *v = s ? fs : vs;
            for (unsigned n = 1; n < 34; n++) {
                unsigned bit = n < 18 ? v->cbufs >> n & 1 : v->ssbos >> (n - 18) & 1;
                if (!bit) continue;
                e[ne].dstBinding = 40u * (unsigned)s + (n < 18 ? n : 20 + n - 18); e[ne].dstArrayElement = 0; e[ne].descriptorCount = 1;
                e[ne].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; e[ne].offset = ne * sizeof(VkDescriptorBufferInfo); e[ne].stride = sizeof(VkDescriptorBufferInfo);
                ne++;
            }
        }
        if (!ne) return VK_NULL_HANDLE;
        VkDescriptorUpdateTemplateCreateInfo ci = {VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO};
        ci.descriptorUpdateEntryCount = ne; ci.pDescriptorUpdateEntries = e; ci.templateType = VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET; ci.descriptorSetLayout = dl;
        if (vkCreateDescriptorUpdateTemplate(V.device, &ci, NULL, &g_ut[h].t) != VK_SUCCESS) { g_ut[h].t = VK_NULL_HANDLE; return VK_NULL_HANDLE; }
        g_ut[h].dl = dl; g_ut[h].a = a; g_ut[h].b = b; g_ut_n++;
        return g_ut[h].t;
    }
    return VK_NULL_HANDLE;                         /* a crowded table: vkUpdateDescriptorSets */
}
static struct { uint64_t key; VkDescriptorSet set; uint32_t gen; VkDescriptorSetLayout dl; int n, off; } g_tset[4096];      /* texture sets of the command buffer being recorded */
static struct { VTex *d2, *d1, *d3; VkImageView v[7]; } g_dummy;
static struct { VkImageView view; VkSampler smp; VkImageLayout layout; Tex *tex; } g_dtex[160], g_tset_list[32768];      /* g_tset_list: the lists of the cached sets, for the full comparison (tex: TEST ONLY, WT_VK_DUMPTEXFMT) */
static int g_ndtex;
static int g_ptm_on = -1;                          /* [Recomps#1] WT_VK_PREPTIME (draw_prepare) */
const LONG64 *nvn_front_ww_times(void);            /* nvn_gl.c */
static LONG64 g_ptr[4], g_ptr_n;                   /* its split of resolve_sampler: handle, image, view + layout, sampler; samplers resolved */
static int shlog_on(void);                         /* [Recomps#1] TEST ONLY: WT_VK_SHLOG (above exec) */
static int drawlog_on(void);                       /* [Recomps#1] TEST ONLY: WT_VK_DRAWLOG (below) */
static int framelog_on(void) {                     /* [witchtime] TEST ONLY: WT_VK_FRAMELOG=<first>,<last>: texture uploads of those frames (FRU lines) */
    static long long a = -2, b;
    if (a == -2) { const char *e = getenv("WT_VK_FRAMELOG"); a = -1; if (e) { a = atoll(e); b = strchr(e, ',') ? atoll(strchr(e, ',') + 1) : a; } }
    long long f = nvn_front_frame_next();
    return a >= 0 && f >= a && f <= b;
}
/* The colour target of a draw from a kept image is the next level of the depth pyramid (rs_pyramid.h): dropped before the draw
 * fills it. vk_drop lets go of the target, and the next pass makes it again. */
/* [witchtime] issue 118: the target of a tonemap that reads FSR's output (nvn_vk_fsr.c fsr_draw), made again at the picture's scale
 * before the draw fills it; kept there (vt_get2, rs_apply). Shortcut: a read-back of it pending in this frame is dropped with the
 * old image (vk_drop), none is known; the list holds 64 (one target per dynamic-resolution set). */
static void rs_promote(Tex *c) {
    if (c->dead || rs_post_has(c) || !c->vk || !((VTex *)c->vk)->rs) return;
    if (g_rs_npost == 64) { static int said; if (!said++) printf("nvn_vk_scale: a 65th tonemap target stays at the scene's scale\n"); return; }
    g_rs_post[g_rs_npost++] = c;
    g_rs_demoting = 1; vk_drop(K_TEX, c); g_rs_demoting = 0;
    R.col[0].tex = c; R.dyn_dirty = 1;
    printf("nvn_vk_scale: tonemap target %dx%d at the picture's scale (%d listed)\n", c->b.width, c->b.height, g_rs_npost);
}
static void rs_keep_level(Tex *c) {
    if (c->dead || !vt_get(c)->rs || g_rs_nkeep >= 256) return;
    rs_demote(c);
    R.col[0].tex = c;
}
/* The image view and sampler of one declared sampler of stage s. May end the pass (upload, layout change). */
/* [witchtime] aspect ratios: the movies (1600x900 VP9) are drawn by one UI quad, 1280 x 720, into the window texture, which
 * samples the frame's Y plane (R8, the game's 16:9 screen size: 1600x900) and UV plane. Wider or taller than 16:9 the UI's
 * projection (game_shim_eh.c h_ui_ortho) puts it in a centred 16:9 box (pillar- or letterboxed); the rest of the window texture
 * is cleared to black, as on a TV. The game's subtitles are drawn after it by the interface (its 16:9 area). */
static int g_movie_y, g_movie_draw, g_movie_box[4];      /* box: x, y, w, h in the pass's pixels */
/* [witchtime] aspect ratios: the game's screen filters (the Clouds of Erasure's tint, a fight's opening) are effect quads in front
 * of the camera, sized for a 16:9 view, drawn into the half-size target bloom reads: under the wider camera they stopped at the
 * middle 16:9 with a hard edge. Their fragment stages read the screen by gl_FragCoord, so the draw's viewport is simply as
 * much wider. Known by the game's own code (FNV-1a of the vertex stages), which no translator version changes; world effects
 * use the same stages, in the full-size target. The Practice loading screen's haze (vs 9f4eba97, x -8 to 1288, a gradient) is one
 * in the UI's flat projection, which also leaves it short (h_ui_ortho). That stage is the game's general effect quad, so it is
 * taken only under a flat camera (cb3_flat): the world's strips, and those into a 128 x 128 target, are not.
 * shortcut: wider than 16:9 only, the taller camera is not checked; a world effect by the other two stages drawn as a strip into a
 * half-size target would move too, none seen (the frames logged have only the filters there), and in handheld a whole scene can be
 * under that height (the PC runs docked). */
static int cb3_flat(void) {      /* the last row of the camera, c3[32..47] of that vertex stage: floats, as the matrix has -0 in it */
    const Range *u = &R.ubo[0][0];
    if (!u->addr || u->size < 0xc0) return 0;
    const float *c = (const float *)P(u->addr);
    return c[44] == 0.0f && c[45] == 0.0f && c[46] == 0.0f && c[47] == 1.0f;
}
static uint32_t stage_fnv(Stage *st) {
    if (!st->code_fnv) { uint32_t h = 2166136261u; for (int i = 0; i < st->code_len; i++) h = (h ^ st->code[i]) * 16777619u; st->code_fnv = h | 1u; }
    return st->code_fnv;
}
static int g_filter_draw;
/* [witchtime] The game's dither (objects near the camera fade through a screen-door pattern): the fragment stage samples a
 * small tiled texture at gl_FragCoord / its size and discards against it. On a scaled image gl_FragCoord is given in the
 * game's pixels (mx_fcs), so at a ratio that is not a whole number (21:9: 1600 game pixels over 2100) neighbouring pixels
 * read the pattern unevenly and it shows as a coarser grid of crosses. A draw whose fragment stage samples no screen-class
 * image (scaled, or kept at the game's size: those are read by screen position) and samples a small texture (64 x 64 or
 * less: a pattern) gets the image's own pixels instead (mx_fcs 1): the pattern is even, at the image's resolution.
 * [issue 259] A colour array the game draws into is a screen image too, scaled or not: the cloud pass of a stage whose size
 * is not in rs_extra_class (Chapter 6's boss: 800x420x3) is read at gl_FragCoord / the scene's size by the sky's draws, which
 * also sample a 32x32 cube: with the image's own pixels the clouds were cut off at 1 / scale of the picture, streaks beyond. */
static int g_fs_screen, g_fs_small;
static void resolve_sampler(int s, VStage *v, int i) {
    unsigned u = v->smp[i].unit;
    Tex *t = NULL;
    View view;
    SamplerParams sp;
    LONG64 rt0 = g_ptm_on > 0 ? tk() : 0;
    int r = u < 32 ? nvn_front_handle(R.tpool, R.spool, R.nvn_tex[s][u], &t, &view, &sp) : 0;
    if (g_ptm_on > 0) { LONG64 x = tk(); g_ptr[0] += x - rt0; rt0 = x; }
    if ((r & 1) && s == 1 && t->b.format == 0x1 && t->b.target == 1 && t->b.height == g_rs_bh && t->b.width * 9 == t->b.height * 16) g_movie_y = 1;      /* [witchtime] a movie's Y plane */
    g_dtex[g_ndtex].view = g_dummy.v[v->smp[i].dim]; g_dtex[g_ndtex].smp = g_smp_default; g_dtex[g_ndtex].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    g_dtex[g_ndtex].tex = (r & 1) ? t : NULL;      /* TEST ONLY: WT_VK_DUMPTEXFMT reads a sampled plane back */
    if ((r & 1) && dump_active()) dump_note_sampled(t);      /* TEST ONLY: WT_VK_DUMPTEXFMT */
    if (r & 1) {
        Tex *c = s == 1 && R.ncol == 1 ? R.col[0].tex : NULL;
        if (c && rs_pyramid_next(t->b.format, t->b.width, t->b.height, v->in_attr, c->b.format, c->b.width, c->b.height) && RS_ON && rs_keep_has(t)) rs_keep_level(c);
        VTex *vt = vt_get(t);
        if (s == 1 && t == g_rs_fine_kept && rs_fine_on() && R.ncol && R.col[0].tex && rs_extra_class(R.col[0].tex->b.width, R.col[0].tex->b.height)) {      /* [witchtime] issue 126: the mist reads the scaled depth */
            Tex *f = g_rs_fine_full;
            VTex *fv = f && !f->dead ? vt_get(f) : NULL;
            if (fv && fv->rs && fv->samples == 1 && D.f12.samplerFilterMinmax && fmt_supported(fv->fmt, VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT)) {
                t = f; vt = fv; view.set = 0; g_rs_fine_draws++;
                sp.reduction = 1; sp.min = sp.mag = 1;      /* the minimum of the 2x2 texels at the sample, level 0 */
            }
        }
        VkImageView dither = fsr_dither_view(s, u, t, vt, &view);      /* [witchtime] issue 118: this frame's phase of the dither while FSR runs (may end the pass) */
        if (!dither) dither = fsr_up_view(s, t, vt, &view);           /* [witchtime] issue 118: FSR's output for a tonemap at the picture's scale (may end the pass) */
        if (g_ptm_on > 0) { LONG64 x = tk(); g_ptr[1] += x - rt0; rt0 = x; }
        if (s == 1) { if (vt->rs || rs_keep_has(t) || (vt->drawn && t->b.target == 4)) g_fs_screen = 1; else if (t->b.width <= 64 && t->b.height <= 64) g_fs_small = 1; }      /* [witchtime] the dither */
        EView e;
        int attached = R.depth.tex == t, dim = v->smp[i].dim;
        for (int k = 0; k < R.ncol; k++) attached |= R.col[k].tex == t;
        eview_of(t, vt, &view, &e);
        int have = target_dim(e.target);
        int ok = have == dim || (dim == DIM_2D && (have == DIM_2DA || have == DIM_CUBE || have == DIM_CUBEA)) || (dim == DIM_2DA && (have == DIM_2D || have == DIM_CUBE || have == DIM_CUBEA)) ||
                 (dim == DIM_CUBE && have == DIM_CUBEA) || (dim == DIM_CUBEA && have == DIM_CUBE) || (dim == DIM_1D && have == DIM_1DA) || (dim == DIM_1DA && have == DIM_1D) ||
                 ((dim == DIM_CUBE || dim == DIM_CUBEA) && (have == DIM_2DA) && e.nlay >= 6 && vt->w == vt->h);
        if (ok && vt->samples == 1) {
            if (attached && have_targets_live()) { if (!vt->feedback) { vt->feedback = 1; R.feedback++; pass_end(); } vt_layout(vt, VK_IMAGE_LAYOUT_GENERAL); }
            else vt_layout(vt, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            g_dtex[g_ndtex].view = vt_view(vt, &e, dim, 0); g_dtex[g_ndtex].layout = vt->layout;
            if (dither && dim == DIM_2D) { g_dtex[g_ndtex].view = dither; g_dtex[g_ndtex].layout = VK_IMAGE_LAYOUT_GENERAL; }
        } else { static int n; R.dummy_kind++;
            if (n < 3) printf("nvn_vk: (detail of the next line) frame %lld, program #%d, texture format 0x%x, %d x %d x %d, %d levels, draws so far with a dummy for a view-kind mismatch: %lld\n", (long long)nvn_front_frame_next(), R.prog[s] ? R.prog[s]->serial : -1, t->b.format, t->b.width, t->b.height, t->b.depth, nvn_front_tex_levels(t), (long long)R.dummy_kind);
            if (n++ < 20) printf("nvn_vk: texture unit %u of the %s stage: the shader declares view kind %d, the texture is kind %d (target %d, %d samples): a dummy is bound\n", u, s ? "fragment" : "vertex", dim, have, e.target, vt->samples); }
        if (g_ptm_on > 0) { LONG64 x = tk(); g_ptr[2] += x - rt0; rt0 = x; }
        if (s == 5 && vt->rs) {   /* [witchtime] TEST ONLY: WT_VK_RTLOG=1: a compute stage samples a scaled image (once per program and size) */
            static int on = -1; static uint64_t seen[1024]; static int nseen;
            if (on < 0) on = getenv("WT_VK_RTLOG") != NULL;
            uint64_t key = (uint64_t)(R.prog[s] ? R.prog[s]->serial : 0) << 32 ^ (uint64_t)t->b.width << 16 ^ (uint64_t)t->b.height, q;
            for (q = 0; on && q < (uint64_t)nseen && seen[q] != key; q++) {}
            if (on && q == (uint64_t)nseen && nseen < 1024) { seen[nseen++] = key; printf("nvn_vk_rt: TEST: stage 5 program #%d samples a SCALED %dx%d format 0x%x (unit %u)\n", R.prog[s] ? R.prog[s]->serial : -1, t->b.width, t->b.height, t->b.format, u); }
        }
        if (r & 2) g_dtex[g_ndtex].smp = sampler_get(&sp);
        if (drawlog_on()) printf("DLT s%d u%u tex=%p fmt=0x%x %dx%dx%d lv=%d tgt=%d view(fmt=0x%x lvl0=%d nlvl=%d swz=%d%d%d%d) dim=%d have=%d ok=%d rs=%d smp=%d min=%u mag=%u wrap=%u,%u,%u lod=%g..%g bias=%g aniso=%g cmode=%u border=%g,%g,%g,%g\n",
                               s, u, (void *)t, t->b.format, t->b.width, t->b.height, t->b.depth, nvn_front_tex_levels(t), t->b.target, e.format, e.lvl0, e.nlvl, e.swz[0], e.swz[1], e.swz[2], e.swz[3], dim, have, ok, vt->rs,
                               (r & 2) != 0, sp.min, sp.mag, sp.ws, sp.wt, sp.wr, sp.lodmin, sp.lodmax, sp.bias, sp.aniso, sp.cmode, sp.border[0], sp.border[1], sp.border[2], sp.border[3]);      /* TEST ONLY: WT_VK_DRAWLOG */
        if (t->b.width == 1024 && t->b.height == 2048 && shlog_on()) {      /* [Recomps#1] TEST ONLY: WT_VK_SHLOG */
            static long long fr; static int nf;
            if (fr != nvn_front_frame_next()) { fr = nvn_front_frame_next(); nf = 0; }
            if (nf++ < 6) printf("SHS %lld stage=%d prog=#%d unit=%u tex=%p fmt=0x%x view_fmt=0x%x dim=%d shadow=%d smp=%d cmode=%d cfunc=%d layout=%d attached=%d gpu_written=%d\n", fr, s, R.prog[s] ? R.prog[s]->serial : -1, u, (void *)t, t->b.format,
                                 e.format, dim, v->smp[i].shadow, (r & 2) != 0, (r & 2) ? (int)sp.cmode : -1, (r & 2) ? (int)sp.cfunc : -1, (int)vt->layout, attached, t->gpu_written);
        }
        if (g_ptm_on > 0) { LONG64 x = tk(); g_ptr[3] += x - rt0; rt0 = x; }
    }
    g_ndtex++; g_ptr_n++;
}
static int have_targets_live(void);
/* [Recomps#1] TEST ONLY (finding 130): WT_VK_DRAWLOG=<first>,<last>: in those frames (nvn_front_frame_next) every draw prints
 * a "DLD" line (programs, blend, depth-stencil, alpha test, uniform ranges, target) after "DLT" lines of its textures. */
static int drawlog_on(void) {
    static long long a = -2, b;
    if (a == -2) { const char *e = getenv("WT_VK_DRAWLOG"); a = -1; if (e) { a = atoll(e); b = strchr(e, ',') ? atoll(strchr(e, ',') + 1) : a; } }
    if (a < 0) return 0;
    long long f = nvn_front_frame_next();
    return f >= a && f <= b;
}
/* Track O: a rectangle of the game's pixels (scissor, clear) on the scaled images of the pass: every image pixel the
 * rectangle touches (floor of the first edge, ceiling of the last). */
/* [Recomps#1] finding 83: in double and clamped before the conversion to int. Bayonetta 2 clears its depth with the scissor
 * 0,0,2147483647,2147483647; (float)2147483647 * 1.5 converted to int overflowed (INT_MIN on x64), the rectangle came out
 * empty, the depth was never cleared to 1.0 and every depth-tested draw of the 3D scene failed at a scale above 1.0. */
static int rs_dint(double v) { return v >= 2147483647.0 ? 2147483647 : v <= -2147483648.0 ? (int)-2147483647 - 1 : (int)v; }
static void rs_rect(int *x, int *y, int *w, int *h) {
    double x0 = floor((double)*x * R.pass_sx), y0 = floor((double)*y * R.pass_sy);
    double x1 = ceil(((double)*x + *w) * R.pass_sx - 0.001), y1 = ceil(((double)*y + *h) * R.pass_sy - 0.001);
    *x = rs_dint(x0); *y = rs_dint(y0); *w = x1 > x0 ? rs_dint(x1 - x0) : 0; *h = y1 > y0 ? rs_dint(y1 - y0) : 0;
}
static void set_dynamic_state(void) {
    DynSh n;
    uint64_t d = R.ds;
    memset(&n, 0, sizeof n);
    float x = R.have_viewport ? R.viewport[0] : 0, y = R.have_viewport ? R.viewport[1] : 0, w = R.have_viewport ? R.viewport[2] : (float)R.pass_w, h = R.have_viewport ? R.viewport[3] : (float)R.pass_h;
    if (R.pass_rs && R.have_viewport) { x *= R.pass_sx; w *= R.pass_sx; y *= R.pass_sy; h *= R.pass_sy; }      /* track O: the game's rectangle on the scaled image */
    int is_win = (R.ncol > 0 && R.col[0].tex && wintex_is(R.col[0].tex)) || !R.have_targets;
    static int offscreen_vp = -1;
    if (offscreen_vp < 0) {
        const char *evp = getenv("WT_VK_OFFSCREEN_VP");
        offscreen_vp = evp ? atoi(evp) : 1;
    }
    if (offscreen_vp && !is_win) {
        n.vp.x = x;
        n.vp.y = y;
        n.vp.width = w;
        n.vp.height = h;
    } else {
        n.vp.x = x;
        n.vp.y = y + h;
        n.vp.width = w;
        n.vp.height = -h;
    }
    n.vp.minDepth = R.drange[0];
    n.vp.maxDepth = R.drange[1];      /* NVN upper-left origin: clip y = +1 is row y (design, section 3) */
    if (n.vp.minDepth < 0) n.vp.minDepth = 0; if (n.vp.maxDepth > 1) n.vp.maxDepth = 1;
    int sx = R.have_scissor ? R.scissor[0] : 0, sy = R.have_scissor ? R.scissor[1] : 0, sw = R.have_scissor ? R.scissor[2] : R.pass_w, sh = R.have_scissor ? R.scissor[3] : R.pass_h;
    if (R.pass_rs && R.have_scissor) rs_rect(&sx, &sy, &sw, &sh);
    if (sx < 0) { sw += sx; sx = 0; } if (sy < 0) { sh += sy; sy = 0; }
    if (sx > R.pass_w) sx = R.pass_w; if (sy > R.pass_h) sy = R.pass_h;
    if (sw > R.pass_w - sx) sw = R.pass_w - sx; if (sh > R.pass_h - sy) sh = R.pass_h - sy;
    n.sc.offset.x = sx; n.sc.offset.y = sy; n.sc.extent.width = (uint32_t)(sw > 0 ? sw : 0); n.sc.extent.height = (uint32_t)(sh > 0 ? sh : 0);
    if (g_filter_draw) { float k = rs_xstretch(); n.vp.x -= n.vp.width * (k - 1.0f) * 0.5f; n.vp.width *= k; }      /* [witchtime] the screen filter (stage_fnv) */
    if (g_movie_draw && R.pass_w > 0 && R.pass_h > 0) {      /* [witchtime] the movie in a centred 16:9 box (resolve_sampler) */
        int bw = R.pass_w, bh = R.pass_h;
        if ((double)R.pass_w * 9 > (double)R.pass_h * 16) bw = (int)((double)R.pass_h * 16 / 9 + 0.5); else bh = (int)((double)R.pass_w * 9 / 16 + 0.5);
        g_movie_box[0] = (R.pass_w - bw) / 2; g_movie_box[1] = (R.pass_h - bh) / 2; g_movie_box[2] = bw; g_movie_box[3] = bh;
        n.sc.offset.x = g_movie_box[0]; n.sc.offset.y = g_movie_box[1]; n.sc.extent.width = (uint32_t)bw; n.sc.extent.height = (uint32_t)bh;
    }
    if (R.pass_rs && D.f2.features.wideLines) { float lw = R.line_width * R.pass_sx; n.lw = lw < V.props.limits.lineWidthRange[0] ? V.props.limits.lineWidthRange[0] : lw; }
    else n.lw = D.f2.features.wideLines ? R.line_width : 1.0f;
    {   /* session 13, TEST ONLY (the missing stage pieces on zelda_temple): WT_VK_TEST bits: 1 no culling, 2 depth clamp always on, 4 no depth bias */
        static int tst = -1;
        if (tst < 0) tst = getenv("WT_VK_TEST") ? atoi(getenv("WT_VK_TEST")) : 0;
        g_vk_test = tst;
    }
    if (!(g_vk_test & 4)) { n.bias[0] = R.polyoff[1]; n.bias[1] = D.f2.features.depthBiasClamp ? R.polyoff[2] : 0.0f; n.bias[2] = R.polyoff[0]; }
    memcpy(n.blendc, R.blendc, sizeof n.blendc);
    n.scm[0] = (uint32_t)R.svmask[0]; n.scm[1] = (uint32_t)R.svmask[1]; n.swm[0] = (uint32_t)R.swmask[0]; n.swm[1] = (uint32_t)R.swmask[1]; n.sref[0] = (uint32_t)R.sref[0]; n.sref[1] = (uint32_t)R.sref[1];
    n.cull = (g_vk_test & 1) ? VK_CULL_MODE_NONE : (uint32_t)(R.poly[0] & 3);
    {
        static int flipface = -1;
        if (flipface < 0) {
            const char *eff = getenv("WT_FLIPFACE");
            if (!eff) eff = getenv("WT_VK_FLIPFACE");
            flipface = eff ? atoi(eff) : 0;
        }
        int vp_flipped = (n.vp.height < 0.0f);
        int is_ccw = (R.poly[1] != 0) ^ (flipface != 0) ^ vp_flipped;
        n.ff = is_ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    }
    n.dte = (uint32_t)(d & 1); n.dwe = (uint32_t)((d >> 1) & 1);
    { unsigned f = (unsigned)(d >> 4) & 15; VkCompareOp op = (VkCompareOp)(f >= 1 && f <= 8 ? f - 1 : 7);
      if ((g_vk_test & 32) && op == VK_COMPARE_OP_EQUAL) op = VK_COMPARE_OP_ALWAYS;      /* session 14, TEST: WT_VK_TEST bit 32: a depth test "equal" passes always (is the missing wall an equal-depth pass after a depth pre-pass?) */
      if ((g_vk_test & 128) && op == VK_COMPARE_OP_EQUAL) op = VK_COMPARE_OP_LESS_OR_EQUAL;      /* round 17, TEST: bit 128 / 256: "equal" becomes less-or-equal / greater-or-equal */
      if ((g_vk_test & 256) && op == VK_COMPARE_OP_EQUAL) op = VK_COMPARE_OP_GREATER_OR_EQUAL;
      if ((g_vk_test & 64) && (d & 1)) { static LONG64 nop[8]; if (nop[op & 7]++ == 0) printf("nvn_vk: TEST: depth compare op %d in use (0 never, 1 less, 2 equal, 3 less-or-equal, 4 greater, 5 not equal, 6 greater-or-equal, 7 always), depth write %d\n", (int)op, (int)((d >> 1) & 1)); }
      n.dop = (uint32_t)op; }
    n.ste = (uint32_t)((d >> 2) & 1);
    {   static const uint8_t op[9] = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INCREMENT_AND_CLAMP, VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_INVERT,
                                      VK_STENCIL_OP_INCREMENT_AND_WRAP, VK_STENCIL_OP_DECREMENT_AND_WRAP};
#define SOP(sh) ((uint32_t)op[((d >> (sh)) & 15) < 9 ? ((d >> (sh)) & 15) : 1])
#define SFN(sh) ((uint32_t)((((d >> (sh)) & 15) >= 1 && ((d >> (sh)) & 15) <= 8) ? ((d >> (sh)) & 15) - 1 : 7))
        n.sop[0][0] = SOP(16); n.sop[0][1] = SOP(24); n.sop[0][2] = SOP(20); n.sop[0][3] = SFN(8);       /* (fail, pass, depth fail, compare); NVN order: stencil fail, depth fail, depth pass */
        n.sop[1][0] = SOP(28); n.sop[1][1] = SOP(36); n.sop[1][2] = SOP(32); n.sop[1][3] = SFN(12);
#undef SOP
#undef SFN
    }
    n.dbe = (uint32_t)((R.poly[3] >> (R.poly[2] < 3 ? R.poly[2] : 2)) & 1);          /* offset enable bits: point, line, fill; the polygon mode picks one */
    n.rd = (uint32_t)R.rast_discard;
    n.dbt = D.f2.features.depthBounds && R.dbounds_on; n.dbr[0] = R.dbounds[0]; n.dbr[1] = R.dbounds[1];      /* [witchtime] values in [0, 1], set by OP_DEPTHBOUNDS */
    int all = !g_dsh_ok || !dsh_on(), sent = 0;
    const DynSh *o = &g_dsh;
#define DIFF(f) (all || memcmp(&n.f, &o->f, sizeof n.f))
    if (DIFF(vp)) { vkCmdSetViewport(R.cmd, 0, 1, &n.vp); sent++; }
    if (DIFF(sc)) { vkCmdSetScissor(R.cmd, 0, 1, &n.sc); sent++; }
    if (DIFF(lw)) { vkCmdSetLineWidth(R.cmd, n.lw); sent++; }
    if (DIFF(bias)) { vkCmdSetDepthBias(R.cmd, n.bias[0], n.bias[1], n.bias[2]); sent++; }
    if (DIFF(blendc)) { vkCmdSetBlendConstants(R.cmd, n.blendc); sent++; }
    if (all || n.scm[0] != o->scm[0]) { vkCmdSetStencilCompareMask(R.cmd, VK_STENCIL_FACE_FRONT_BIT, n.scm[0]); sent++; }
    if (all || n.scm[1] != o->scm[1]) { vkCmdSetStencilCompareMask(R.cmd, VK_STENCIL_FACE_BACK_BIT, n.scm[1]); sent++; }
    if (all || n.swm[0] != o->swm[0]) { vkCmdSetStencilWriteMask(R.cmd, VK_STENCIL_FACE_FRONT_BIT, n.swm[0]); sent++; }
    if (all || n.swm[1] != o->swm[1]) { vkCmdSetStencilWriteMask(R.cmd, VK_STENCIL_FACE_BACK_BIT, n.swm[1]); sent++; }
    if (all || n.sref[0] != o->sref[0]) { vkCmdSetStencilReference(R.cmd, VK_STENCIL_FACE_FRONT_BIT, n.sref[0]); sent++; }
    if (all || n.sref[1] != o->sref[1]) { vkCmdSetStencilReference(R.cmd, VK_STENCIL_FACE_BACK_BIT, n.sref[1]); sent++; }
    if (DIFF(cull)) { vkCmdSetCullMode(R.cmd, n.cull); sent++; }
    if (DIFF(ff)) { vkCmdSetFrontFace(R.cmd, (VkFrontFace)n.ff); sent++; }
    if (DIFF(dte)) { vkCmdSetDepthTestEnable(R.cmd, n.dte); sent++; }
    if (DIFF(dwe)) { vkCmdSetDepthWriteEnable(R.cmd, n.dwe); sent++; }
    if (DIFF(dop)) { vkCmdSetDepthCompareOp(R.cmd, (VkCompareOp)n.dop); sent++; }
    if (DIFF(ste)) { vkCmdSetStencilTestEnable(R.cmd, n.ste); sent++; }
    if (all || memcmp(n.sop[0], o->sop[0], sizeof n.sop[0])) { vkCmdSetStencilOp(R.cmd, VK_STENCIL_FACE_FRONT_BIT, (VkStencilOp)n.sop[0][0], (VkStencilOp)n.sop[0][1], (VkStencilOp)n.sop[0][2], (VkCompareOp)n.sop[0][3]); sent++; }
    if (all || memcmp(n.sop[1], o->sop[1], sizeof n.sop[1])) { vkCmdSetStencilOp(R.cmd, VK_STENCIL_FACE_BACK_BIT, (VkStencilOp)n.sop[1][0], (VkStencilOp)n.sop[1][1], (VkStencilOp)n.sop[1][2], (VkCompareOp)n.sop[1][3]); sent++; }
    if (DIFF(dbe)) { vkCmdSetDepthBiasEnable(R.cmd, n.dbe); sent++; }
    if (DIFF(rd)) { vkCmdSetRasterizerDiscardEnable(R.cmd, n.rd); sent++; }
    if (D.f2.features.depthBounds && DIFF(dbt)) { vkCmdSetDepthBoundsTestEnable(R.cmd, n.dbt); sent++; }
    if (D.f2.features.depthBounds && DIFF(dbr)) { vkCmdSetDepthBounds(R.cmd, n.dbr[0], n.dbr[1]); sent++; }
#undef DIFF
    g_dsh = n; g_dsh_ok = 1;
    g_dsh_sent += sent; g_dsh_kept += 23 - sent;
}
static int have_targets_live(void) { return R.in_pass || R.have_targets; }
/* Session 4: the state that left the pipeline key (VK_EXT_extended_dynamic_state3). Set after a pipeline is bound, whenever
 * one of the values changed, the pass changed, or a pipeline of our own (static state) was bound in between. */
static void set_dynamic_state3(int samples) {
    DynSh3 n;
    memset(&n, 0, sizeof n);
    uint32_t cnt = V.props.limits.maxColorAttachments < 8 ? V.props.limits.maxColorAttachments : 8;
    for (int i = 0; i < 8; i++) {
        const uint8_t *b = R.blend[i];
        n.en[i] = R.blend_on >> i & 1; n.wm[i] = (R.chanmask >> (i * 4)) & 15;
        n.eq[i].srcColorBlendFactor = blend_factor(b[0]); n.eq[i].dstColorBlendFactor = blend_factor(b[1]); n.eq[i].colorBlendOp = blend_op(b[4]);
        n.eq[i].srcAlphaBlendFactor = blend_factor(b[2]); n.eq[i].dstAlphaBlendFactor = blend_factor(b[3]); n.eq[i].alphaBlendOp = blend_op(b[5]);
    }
    n.poly = R.poly[2] == 0 ? VK_POLYGON_MODE_POINT : R.poly[2] == 1 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    {   static int fa2c = -1;                      /* TEST ONLY: WT_VK_TEST bit 1024: alpha to coverage on for every draw, as AMD's Polaris driver does (issue 50) */
        if (fa2c < 0) fa2c = getenv("WT_VK_TEST") && (atoi(getenv("WT_VK_TEST")) & 1024);
        n.a2c = R.ms[1] != 0 || fa2c; }
    n.smask = R.sample_mask; n.samples = (uint32_t)(samples ? samples : 1);
    n.dclamp = R.depth_clamp != 0 || (g_vk_test & 2);
    int all = !g_dsh3_ok || !dsh_on(), sent = 0;
    const DynSh3 *o = &g_dsh3;
    if (all || memcmp(n.en, o->en, sizeof n.en)) { vkCmdSetColorBlendEnableEXT(R.cmd, 0, cnt, n.en); sent++; }
    if (all || memcmp(n.eq, o->eq, sizeof n.eq)) { vkCmdSetColorBlendEquationEXT(R.cmd, 0, cnt, n.eq); sent++; }
    if (all || memcmp(n.wm, o->wm, sizeof n.wm)) { vkCmdSetColorWriteMaskEXT(R.cmd, 0, cnt, n.wm); sent++; }
    if (all || n.poly != o->poly) { vkCmdSetPolygonModeEXT(R.cmd, (VkPolygonMode)n.poly); sent++; }
    if (D.dyn_a2c && (all || n.a2c != o->a2c)) { vkCmdSetAlphaToCoverageEnableEXT(R.cmd, n.a2c); sent++; }
    if (all || n.smask != o->smask || n.samples != o->samples) { VkSampleMask m = n.smask; vkCmdSetSampleMaskEXT(R.cmd, (VkSampleCountFlagBits)n.samples, &m); sent++; }
    if (D.f2.features.depthClamp && (all || n.dclamp != o->dclamp)) { vkCmdSetDepthClampEnableEXT(R.cmd, n.dclamp); sent++; }
    g_dsh3 = n; g_dsh3_ok = 1;
    g_dsh_sent += sent; g_dsh_kept += 7 - sent;
    R.dyn3_samples = samples;
}

