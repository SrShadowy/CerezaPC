/*
 * CerezaPC Vulkan Engine — Frame Presentation, Swapchain Blit & Screenshots
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

static void vk_present(void *arg) { vk_present2(arg, 0); }
static void vk_present2(void *arg, int progress) {
    PresentJob *j = arg;
    static int shot = -2, every, shot_from, shot_to;
    if (!V.alive) return;
    LONG64 t_present = tk();
    LONG64 tp[8] = {0, 0, 0, 0, 0, 0, 0, 0};      /* round 17: the present job timed in parts ("nvn_vk_presentlong:"): after the barrier, before / after the kept present of the last frame, after the acquire, after the blit's submission, after the present call, after the front end's frame end */
    Tex *t = j->win && j->index >= 0 && j->index < j->win->count ? j->win->tex[j->index] : NULL;
    VTex *vt = t && !t->dead ? t->vk : NULL;
    LONG64 frame = nvn_front_frame_next();
    {   /* session 12, TEST ONLY: WT_VK_WD_TEST=<frame>[,<seconds>] holds the render thread at that frame (default 12 s), to see the watchdog's report */
        static int wt = -2, ws = 12;
        if (wt == -2) { const char *e = getenv("WT_VK_WD_TEST"); wt = e ? atoi(e) : -1; if (e && strchr(e, ',')) ws = atoi(strchr(e, ',') + 1); }
        if (wt > 0 && frame == wt && !progress) { printf("nvn_vk_watchdog: TEST: the render thread is held %d s at frame %lld (WT_VK_WD_TEST)\n", ws, (long long)frame); fflush(stdout); wt = -1; Sleep((DWORD)ws * 1000); }
    }
    if (progress) goto swap;
    fsr_present();                                 /* [witchtime] issue 118 */
    if (g_tl_t0 && g_tl_first) { LONG64 now = tk(); g_tl_sum[0] += g_tl_first - g_tl_t0; g_tl_sum[1] += g_tl_last - g_tl_t0; g_tl_sum[2] += now - g_tl_t0; g_tl_n++; g_tl_first = 0; }
    if (g_pt_on > 0 && g_in_fight) g_pt_frames++;
    if (j->win) for (int i = 0; i < j->win->count && i < 8; i++) wintex_note(j->win->tex[i]);
    g_pcm_last = *j;                               /* [witchtime] shown again under the PC menu while it holds the game */
    g_ovl.bar_arg = arg;
    g_wd_where = 1;
    m4_barrier(frame, R.frame_draws);
    prep_first_hold(frame);                        /* session 14: the first-run preparation screen (returns at once on every later present) */
    g_wd_where = 0;
    g_ovl.bar_arg = NULL;
    tp[0] = tk();
    /* the thin bar of a normal frame: the store being read, or the preparation running, and no fight near */
    g_ovl.thick = 0;
    if ((g_prep_state == 5 || g_prep_state == 1) && !fight_recent()) {
        g_ovl.thick = 4;
        g_ovl.frac = g_prep_state == 5 ? (float)g_store_pct / 100.0f : g_prep_nfiles ? (float)g_pq_done / (float)(g_pq_queued > 0 ? g_pq_queued + (LONG64)(g_prep_nfiles - g_prep_read) * 90 : 1) : 0;      /* about 90 variations a file */
    }
    g_render_tid = GetCurrentThreadId();
    if (g_skip_fr_n) { g_skip_frames++; printf("nvn_vk_skipf: frame %lld (%s): %lld draws left out (shader_wait = skip)\n", (long long)frame, g_in_fight ? "fight" : "no fight", (long long)g_skip_fr_n); g_skip_fr_n = 0; }
    if (shot == -2) { shot = getenv("WT_SHOT") ? atoi(getenv("WT_SHOT")) : -1; every = getenv("WT_SHOT_EVERY") ? atoi(getenv("WT_SHOT_EVERY")) : 0; shot_from = getenv("WT_SHOT_FROM") ? atoi(getenv("WT_SHOT_FROM")) : 0; shot_to = getenv("WT_SHOT_TO") ? atoi(getenv("WT_SHOT_TO")) : 0x7fffffff; }
    pass_end();
    if (g_dump_on && frame == g_dump_frame) dump_flush();      /* [Recomps#1] TEST ONLY: WT_VK_DUMPTEX */
    { int step = nvn_front_take_step_shot(); if (step && vt) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sstep_%03d.bmp", dir ? dir : "", dir ? "/" : "", step - 1); save_bmp_vk(path, vt); } }
    nvn_front_draw_tag_clear();
    if (j->shot_fight && vt) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sfight_%05d.bmp", dir ? dir : "", dir ? "/" : "", j->shot_fight); save_bmp_vk(path, vt); printf("shot: fight frame %d saved at presented frame %lld (Vulkan)\n", j->shot_fight, (long long)frame); }      /* session 13, WT_SHOT_FIGHT */
    if (vt && (frame == shot || (every > 0 && frame >= shot_from && frame <= shot_to && frame % every == 0))) {
        char path[300];
        const char *dir = getenv("WT_SHOT_DIR");
        snprintf(path, sizeof path, "%s%sframe_%lld.bmp", dir ? dir : "", dir ? "/" : "", (long long)frame);
        save_bmp_vk(path, vt);
    }
    {   /* round 18, TEST: WT_SHOT_BURST=<period>,<length>[,<from>]: of the presented frames with a fight in them (counted
         * here), <length> consecutive ones every <period> are saved as burst_<fight present>_<presented frame>.bmp */
        static int bper = -2, blen, bfrom;
        static LONG64 ffn;
        if (bper == -2) { const char *e = getenv("WT_SHOT_BURST"); bper = -1; if (e) sscanf(e, "%d,%d,%d", &bper, &blen, &bfrom); }
        if (bper > 0 && g_in_fight) {
            ffn++;
            if (vt && ffn >= bfrom && ffn % bper < blen) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sburst_%06lld_%lld.bmp", dir ? dir : "", dir ? "/" : "", (long long)ffn, (long long)frame); save_bmp_vk(path, vt); }
        }
    }
    {   /* round 18: WT_VK_CAPKEY=1 (F9) or =<virtual key code>: when the key goes down the next 12 presented frames are
         * saved as cap_<press>_<presented frame>.bmp in WT_SHOT_DIR, and with WT_DRAWTAG=1 the draws of those frames are
         * printed (DT / DTV lines, tag = the presented frame modulo 100000 + 100000). For the player who SEES a picture fault
         * that scripted runs do not show: press while it is on screen. One GetAsyncKeyState per frame, only with the variable. */
        static int ck = -2, left, was_down;
        static LONG64 press;
        if (ck == -2) { const char *e = getenv("WT_VK_CAPKEY"); ck = e ? (atoi(e) > 1 ? atoi(e) : 0x78) : 0; if (ck) printf("nvn_vk_capture: key 0x%x saves 12 consecutive frames (WT_VK_CAPKEY)\n", ck); }
        if (ck) {
            int down = (GetAsyncKeyState(ck) & 0x8000) != 0;
            if (down && !was_down && !left) { left = 12; press++; printf("nvn_vk_capture: press %lld at presented frame %lld (%s): 12 frames follow\n", (long long)press, (long long)frame, g_in_fight ? "fight" : "no fight"); }
            was_down = down;
            if (left && vt) {
                char path[300]; const char *dir = getenv("WT_SHOT_DIR");
                snprintf(path, sizeof path, "%s%scap_%02lld_%lld.bmp", dir ? dir : "", dir ? "/" : "", (long long)press, (long long)frame);
                save_bmp_vk(path, vt);
                if (--left) { extern volatile LONG g_drawtag_next; InterlockedExchange(&g_drawtag_next, (LONG)((frame + 1) % 100000) + 100000); }
            }
        }
    }
    {   /* session 9, WT_SHOT_BATTLE=<n>: one picture at the n-th battle frame (dispatches and more than 120 draws), i.e. at the
         * same moment of the fight whatever the loading took: battle_<n>.bmp in WT_SHOT_DIR */
        static int bshot = -2;
        if (bshot == -2) bshot = getenv("WT_SHOT_BATTLE") ? atoi(getenv("WT_SHOT_BATTLE")) : -1;
        if (vt && bshot > 0 && g_battle_frames == bshot) {
            char path[300];
            const char *dir = getenv("WT_SHOT_DIR");
            snprintf(path, sizeof path, "%s%sbattle_%d.bmp", dir ? dir : "", dir ? "/" : "", bshot);
            save_bmp_vk(path, vt);
            printf("nvn_vk: picture of battle frame %d saved at frame %lld: %s\n", bshot, (long long)frame, path);
            bshot = -1;
        }
    }
swap: ;
    pass_end();
    tp[1] = tk();
    present_flush();
    tp[2] = tk();                               /* session 14: a present still kept for its tick goes out before the next one is made */
    if (g_pend_recreate) { g_pend_recreate = 0; cmd_wait_all(); swapchain_destroy(); InterlockedIncrement64(&g_vk_recreated); }
    /* an extra present of a held loading screen: everything submitted so far is waited for first, so that the semaphore pair
     * taken below has no pending operation (validation run s11v2: VUID-vkAcquireNextImageKHR-semaphore-01779, three times,
     * all at such presents: with one submission a present the pair came round before its command buffer had been waited for) */
    if (progress) cmd_wait_all();
    /* The swapchain has the window texture's colour class: a blit between them then keeps the stored values (the OpenGL
     * path blits with FRAMEBUFFER_SRGB off). */
    VkFormat want = vt && (vt->fmt == VK_FORMAT_R8G8B8A8_SRGB || vt->fmt == VK_FORMAT_B8G8R8A8_SRGB) ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
    if (want != V.format.format) { cmd_wait_all(); swapchain_destroy(); V.format.format = want; printf("nvn_vk: swapchain format %d (the window texture's colour class)\n", (int)want); }
    hdr_shot_write();                              /* TEST ONLY: WT_HDR_SHOT */
    if (V.swapchain && hdr_mode_want() != V.hdr) { cmd_wait_all(); swapchain_destroy(); InterlockedIncrement64(&g_vk_recreated); }      /* [Recomps#1] finding 147: Windows' HDR switch changed for this monitor */
    /* [witchtime] issue 119: with a generated picture (fg_make) the rest runs twice: first for that picture, presented as
     * the frame was until now (at its tick), then for the frame itself, kept for half a frame later (g_pend[1]) */
    VTex *vt_real = vt, *gen = !progress && vt && vt->samples == 1 ? fg_make(t, vt, t_present) : NULL;
    for (int fgp = gen ? 0 : 1; fgp < 2; fgp++) {
    VTex *vt = fgp ? vt_real : gen;
    uint32_t index = 0;
    VkResult r = VK_SUCCESS;
    /* one pair of semaphores per present, 8 in turn: a semaphore handed to vkAcquireNextImageKHR must not still be waited
     * for by an earlier submission (validation layer: VUID-vkAcquireNextImageKHR-semaphore-01779) */
    g_isem = (g_isem + 1) % 8;
    if (!g_sem[g_isem][0]) { VkSemaphoreCreateInfo smi = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VKC(vkCreateSemaphore(V.device, &smi, NULL, &g_sem[g_isem][0])); VKC(vkCreateSemaphore(V.device, &smi, NULL, &g_sem[g_isem][1])); }
    VkSemaphore acq = g_sem[g_isem][0], rend = g_sem[g_isem][1];
    int ok = V.swapchain || swapchain_create();
    InterlockedIncrement64(&g_wd_try);
    if (ok) {
        g_wd_where = 2;
        r = vkAcquireNextImageKHR(V.device, V.swapchain, 1000000000ull, acq, NULL, &index);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) { cmd_wait_all(); swapchain_destroy(); InterlockedIncrement64(&g_vk_recreated); ok = swapchain_create(); if (ok) r = vkAcquireNextImageKHR(V.device, V.swapchain, 1000000000ull, acq, NULL, &index); }
        if (ok && r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { vk_ok("vkAcquireNextImageKHR", r); ok = 0; }
    }
    tp[7] = tk();
    if (!ok) { InterlockedIncrement64(&g_vk_skipped); cmd_submit(NULL, NULL); }
    else {
        int suboptimal = r == VK_SUBOPTIMAL_KHR;
        VkImageSubresourceRange sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        {   /* session 11: the semaphore a present waits for is one PER SWAPCHAIN IMAGE (validation run s11v3, twice in 9,783
             * frames: VUID-vkQueueSubmit-pSignalSemaphores-00067, "may still be in use by the swapchain", when the driver
             * hands out the same image many times in a row and the ring of 8 comes round); the acquire semaphore stays in the ring */
            if (index < 16) {
                if (!g_sem_img[index]) { VkSemaphoreCreateInfo smi2 = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VKC(vkCreateSemaphore(V.device, &smi2, NULL, &g_sem_img[index])); }
                rend = g_sem_img[index];
            }
        }
        cmd_begin();
        int fl_layout = vt ? (int)vt->layout : -1, fl_s4[4] = {0, 0, vt ? vt->w : 0, vt ? vt->h : 0};
        if (vt) vt_layout(vt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        cmd_begin();
        g_hdr.frame = frame; g_hdr.rect[2] = 0;
        VkImage tgt = V.hdr ? hdr_picture(want) : V.images[index];      /* [Recomps#1] finding 147: in HDR the 8-bit picture, which hdr_pass writes into the swapchain image */
        image_barrier(tgt, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        if (vt && vt->samples == 1 && !(progress && g_ovl.screen)) {      /* the first-run screen is ours: a dark picture, not the game's frame */
            VkImageBlit b;
            int s4[4] = {0, 0, vt->w, vt->h};
            if (j->win->crop[2] > 0 && j->win->crop[3] > 0) memcpy(s4, j->win->crop, sizeof s4);
            if (vt->rs && j->win->crop[2] > 0 && j->win->crop[3] > 0) {      /* track O: the crop is in the game's pixels */
                int x1 = rs_edge(s4[0] + s4[2], vt->sx, vt->w), y1 = rs_edge(s4[1] + s4[3], vt->sy, vt->h);
                s4[0] = rs_edge(s4[0], vt->sx, vt->w); s4[1] = rs_edge(s4[1], vt->sy, vt->h); s4[2] = x1 - s4[0]; s4[3] = y1 - s4[1];
            }
            memcpy(fl_s4, s4, sizeof fl_s4);           /* PR #8: taken BEFORE rs_reduce: fl_capture reads this rectangle of vt itself, not of a reduction step */
            VTex *src = vt;
            if (vt->rs && vt->sx > 1.0f) rs_reduce(&src, s4, (int)V.extent.width, (int)V.extent.height);      /* PR #8 (stephenjayakar): track O, supersampling: halved in 2:1 steps to at most twice the window */
            memset(&b, 0, sizeof b);
            b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; b.srcSubresource.layerCount = 1; b.dstSubresource = b.srcSubresource;
            b.srcOffsets[0].x = s4[0]; b.srcOffsets[0].y = s4[1]; b.srcOffsets[1].x = s4[0] + s4[2]; b.srcOffsets[1].y = s4[1] + s4[3]; b.srcOffsets[1].z = 1;
            b.dstOffsets[1].x = (int32_t)V.extent.width; b.dstOffsets[1].y = (int32_t)V.extent.height; b.dstOffsets[1].z = 1;
            {   /* [Recomps#1] aspect = keep (graphics.ini, the default): in a window of another shape (an ultrawide monitor in
                 * borderless or fullscreen mode) the picture keeps its shape, centred, with black bars at the sides or at the
                 * top and bottom; stretch = it fills the window, as before. The shape is the game's crop (fl_s4, before rs_reduce). */
                int W = (int)V.extent.width, H = (int)V.extent.height, pw = fl_s4[2], ph = fl_s4[3];
                if (!gfx_options()->aspect_stretch && pw > 0 && ph > 0 && W > 0 && H > 0) {
                    long long ww = (long long)W * ph, hh = (long long)H * pw;      /* W/H against pw/ph, in integers */
                    int x0 = 0, y0 = 0, w = W, h = H;
                    if (ww > hh + ph) { w = (int)((long long)H * pw / ph); x0 = (W - w) / 2; }          /* wider: bars left and right */
                    else if (hh > ww + pw) { h = (int)((long long)W * ph / pw); y0 = (H - h) / 2; }     /* taller: bars top and bottom */
                    if (x0 > 0 || y0 > 0) {
                        VkClearColorValue z; memset(&z, 0, sizeof z); z.float32[3] = 1.0f;
                        vkCmdClearColorImage(R.cmd, tgt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &sr);
                        xfer_wait();      /* the clear before the blit into the same image */
                        b.dstOffsets[0].x = x0; b.dstOffsets[0].y = y0; b.dstOffsets[1].x = x0 + w; b.dstOffsets[1].y = y0 + h;
                    }
                }
            }
            g_hdr.rect[0] = (float)b.dstOffsets[0].x; g_hdr.rect[1] = (float)b.dstOffsets[0].y; g_hdr.rect[2] = (float)(b.dstOffsets[1].x - b.dstOffsets[0].x); g_hdr.rect[3] = (float)(b.dstOffsets[1].y - b.dstOffsets[0].y);
            if (g_pt_on > 0) pt_mark((int)V.extent.width, (int)V.extent.height, 0, 0, 0, 1, 2);
            vkCmdBlitImage(R.cmd, src->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tgt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);      /* PR #8: src = vt, or the last reduction step */
        } else { VkClearColorValue z; memset(&z, 0, sizeof z); z.float32[3] = 1.0f; vkCmdClearColorImage(R.cmd, tgt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &sr); }
        if (fgp) fl_capture(vt, fl_s4, frame, fl_layout);      /* session 13: 16x9 copy of what is presented, for the flash detector */
        overlay_draw(tgt);
        pcm_vk_draw(tgt);                             /* [witchtime] the PC menu's panel (nvn_vk_pcmenu.c); nothing while it is closed */
        if (V.hdr) hdr_pass(index, tgt);              /* [Recomps#1] finding 147: leaves the swapchain image in PRESENT_SRC */
        else image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        InterlockedExchange(&g_hdr_var, hdr_var());   /* [witchtime] the tone map stages of the next frame */
        tp[3] = tk();
        cmd_submit(acq, rend);
        tp[4] = tk();
        VkPresentInfoKHR pr = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pr.waitSemaphoreCount = 1; pr.pWaitSemaphores = &rend; pr.swapchainCount = 1; pr.pSwapchains = &V.swapchain; pr.pImageIndices = &index;
        g_wd_where = 4;
        if (gen && fgp) {                             /* [witchtime] issue 119: the real frame, after its generated picture */
            g_pend[1].sc = V.swapchain; g_pend[1].index = index; g_pend[1].rend = rend; g_pend[1].suboptimal = suboptimal; g_pend[1].fight = g_in_fight; g_pend[1].gen = 0; g_pend[1].on = 1;
            r = VK_SUCCESS;
        } else if (!progress && display_present_defer()) {      /* session 14: the finished frame goes to the window AT THE TICK (display.c): kept here, presented by present_flush */
            g_pend[0].sc = V.swapchain; g_pend[0].index = index; g_pend[0].rend = rend; g_pend[0].suboptimal = suboptimal; g_pend[0].fight = g_in_fight; g_pend[0].gen = gen != NULL; g_pend[0].on = 1;
            if (display_present_due()) present_flush_one(0);
            r = VK_SUCCESS;
        } else {
        r = vkQueuePresentKHR(V.queue, &pr);
        if (!progress) display_present_done(g_in_fight);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR || suboptimal) { cmd_wait_all(); swapchain_destroy(); InterlockedIncrement64(&g_vk_recreated); }
        else vk_ok("vkQueuePresentKHR", r);
        if (gen) fg_arm();
        }
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) { LONG64 nowt = tk(); if (g_gap_prev && nowt - g_gap_prev > g_gap_max) g_gap_max = nowt - g_gap_prev; g_gap_prev = nowt; g_wd_beat = nowt; }      /* session 12: the watchdog's heartbeat = a frame reached the window */
        if (!progress && fgp) InterlockedIncrement64(&g_vk_frames);
    }
    }      /* (the generated picture, then the frame) */
    g_wd_where = 0;
    if (progress) { g_ovl_presents++; return; }
    tp[5] = tk();
    g_tm[4] += tp[5] - t_present;
    nvn_front_frame_end(R.frame_draws, R.frame_skipped, R.frame_clears);
    tp[6] = tk();
    { static LONG64 disp_prev; g_in_fight = R.dispatches != disp_prev; disp_prev = R.dispatches; if (g_in_fight) { g_fight_last = frame; if (g_prep_state == 1) g_prep_fight_frames++; } }      /* a frame with compute dispatches (skinning): fighters are on screen */
    {   /* session 9: per-frame record for the "nvn_vk_gpu_fight:" line */
        static LONG64 t_prev;
        LONG64 t_now = tk();
        int battle = g_in_fight && R.frame_draws > 120;      /* the fight draws 126..450 a frame (entrance over 205), loading screens 38..45 */
        if (battle) g_battle_frames++;
        {   /* how long the way to the fight took (menus are scripted by polls, so two runs differ by their loading) */
            static LONG64 t_first, t_load; static int said;
            LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
            if (!t_first) t_first = t_now;
            if (!battle && R.frame_draws <= 60 && frame > 600) { if (!t_load) t_load = t_now; } else if (!battle && R.frame_draws > 60) t_load = 0;      /* t_load: the start of the run of loading-screen frames before the battle */
            if (battle && !said) { said = 1; printf("nvn_vk: first battle frame is frame %lld, %.1f s after the first present; the loading screen before it lasted %.1f s\n", (long long)frame, (double)(t_now - t_first) / (double)fq.QuadPart, t_load ? (double)(t_now - t_load) / (double)fq.QuadPart : 0.0); }
        }
        if (frame >= 0 && frame < FRSTAT_N) {
            LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
            g_fr_fight[frame] = (uint8_t)battle;
            g_fr_wall[frame] = t_prev ? (float)((double)(t_now - t_prev) * 1000.0 / (double)fq.QuadPart) : 0.0f;
            if (battle && g_battle_frames > 30) {  /* round 16: first draws of a pipeline in this frame against the frame's time */
                static int fl = -1;
                double wall = (double)g_fr_wall[frame], k = 1000.0 / (double)fq.QuadPart;
                if (fl < 0) fl = getenv("WT_VK_FIRSTLOG") && atoi(getenv("WT_VK_FIRSTLOG"));
                g_fu_fight_frames++; if (wall > 20.0) g_fu_fight_slow++;
                if (g_fu_fr_n) {
                    g_fu_frames++; g_fu_total += g_fu_fr_n; g_fu_linked += g_fu_fr_linked; g_fu_made += g_fu_fr_made; g_fu_newsig += g_fu_fr_newsig; g_fu_tk += g_fu_fr_tk;
                    if (wall > 20.0) { g_fu_slow++; if (g_up_fr_n) g_fu_slow_tex++; }
                    if (fl) printf("nvn_vk_first: frame %lld: %lld pipelines drawn for the first time (%lld linked at the draw from ready stage libraries, %lld compiled or waited for, %lld in a pass signature never seen), %.3f ms making them | textures made or read at their use in this frame: %d (%.2f ms, %.0f KB) | %.1f ms since the previous present%s\n",
                                   (long long)frame, (long long)g_fu_fr_n, (long long)g_fu_fr_linked, (long long)g_fu_fr_made, (long long)g_fu_fr_newsig, (double)g_fu_fr_tk * k, g_up_fr_n, (double)g_up_fr_tk * k, (double)g_up_fr_bytes / 1024.0, wall, wall > 20.0 ? "  OVER 20 ms" : "");
                }
            }
            g_fu_fr_n = g_fu_fr_linked = g_fu_fr_made = g_fu_fr_tk = g_fu_fr_newsig = 0;
        }
        t_prev = t_now;
        g_cur_frame = frame + 1;
    }
    {   /* session 8: what this frame paid for textures made or read at their use (hold log), then the textures made ahead */
        LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
        if (holdlog_on() && g_up_fr_tk * 1000 > 3 * fq.QuadPart) { static int nl; if (nl++ < 300) printf("nvn_vk_upl: frame %lld (%s): %d textures made or read at their use, %.1f MB, %.1f ms\n", (long long)frame, g_in_fight ? "fight" : "no fight", g_up_fr_n, (double)g_up_fr_bytes / 1048576.0, (double)g_up_fr_tk * 1000.0 / (double)fq.QuadPart); }
        g_up_fr_tk = g_up_fr_bytes = 0; g_up_fr_n = 0;
        tex_ahead(frame);
    }
    rpt_begin();                                 /* [Recomps#1] to rpt_end below: the reports of this frame in one write */
#define printf rpt_printf
    if (frame % 300 == 0) {                      /* where the render thread's time went, per frame, in the last 300 frames */
        static LONG64 last[12], last_sets, last_flush, last_reused, last_disp;
        LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
        double k = 1000.0 / (double)fq.QuadPart / 300.0;
        if (g_ts_on > 0) { static double ts_last; static LONG64 n_last; printf("nvn_vk_gpu: frames %lld..%lld: GPU time %.2f ms per frame (first to last command of %lld command buffers finished in the window)\n", (long long)frame - 300, (long long)frame, (g_ts_ns - ts_last) / 1e6 / 300.0, (long long)(g_ts_n - n_last)); ts_last = g_ts_ns; n_last = g_ts_n; }
        printf("nvn_vk_perf: frames %lld..%lld ms/frame: batch replay %.2f (of it: dispatch %.2f, draw preparation %.2f, pipelines %.2f, shader modules %.2f), wait for the GPU %.2f, copy-back %.2f (waiting at batch start %.2f), present %.2f | per frame: %.1f dispatches, %.0f descriptor sets allocated, %.0f reused, %.1f submissions | pipelines not made ahead so far: %lld | holds so far: %lld, %.1f ms, longest %.1f ms\n",
               (long long)frame - 300, (long long)frame, (double)(g_tm[3] - last[3]) * k, (double)(g_tm[2] - last[2]) * k, (double)(g_tm[8] - last[8]) * k, (double)(g_tm[5] - last[5]) * k, (double)(g_tm[6] - last[6]) * k,
               (double)(g_tm[0] - last[0]) * k, (double)(g_tm[1] - last[1]) * k, (double)(g_tm[7] - last[7]) * k, (double)(g_tm[4] - last[4]) * k, (double)(R.dispatches - last_disp) / 300.0, (double)(R.sets - last_sets) / 300.0, (double)(R.sets_reused - last_reused) / 300.0, (double)(R.flushes - last_flush) / 300.0, (long long)g_pipe_miss,
               (long long)(g_hold_n[0] + g_hold_n[1] + g_hold_n[2] + g_hold_n[3]), (double)(g_hold_tk[0] + g_hold_tk[1] + g_hold_tk[2] + g_hold_tk[3]) * k * 300.0, (double)g_hold_max * k * 300.0);
        if (g_ptm_on > 0) {
            static LONG64 lpt[12], lpn;
            double d[11];
            for (int i = 0; i < 11; i++) { d[i] = (double)(g_ptm[i] - lpt[i]) * k; lpt[i] = g_ptm[i]; }
            printf("nvn_vk_preptime: frames %lld..%lld ms/frame over %.0f draws/frame: stages %.2f, textures %.2f, uniform/storage buffers %.2f, vertex buffers %.2f, pass %.2f, pipeline %.2f, dynamic state %.2f, vertex input %.2f, buffer descriptors %.2f, texture set %.2f, push constants %.2f\n",
                   (long long)frame - 300, (long long)frame, (double)(g_ptm_n - lpn) / 300.0, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9], d[10]);
            lpn = g_ptm_n;
            static LONG64 lpr[4], lprn, lds, ldk;
            printf("nvn_vk_preptime: frames %lld..%lld textures: %.0f samplers/frame, ms/frame: handle %.2f, image %.2f, view and layout %.2f, sampler %.2f (%d samplers made) | dynamic state commands per frame: %.0f recorded, %.0f left out (WT_VK_DYNSHADOW=%d)\n",
                   (long long)frame - 300, (long long)frame, (double)(g_ptr_n - lprn) / 300.0, (double)(g_ptr[0] - lpr[0]) * k, (double)(g_ptr[1] - lpr[1]) * k, (double)(g_ptr[2] - lpr[2]) * k, (double)(g_ptr[3] - lpr[3]) * k, g_nsmp,
                   (double)(g_dsh_sent - lds) / 300.0, (double)(g_dsh_kept - ldk) / 300.0, dsh_on());
            memcpy(lpr, g_ptr, sizeof lpr); lprn = g_ptr_n; lds = g_dsh_sent; ldk = g_dsh_kept;
            {   const LONG64 *ww = nvn_front_ww_times(); static LONG64 lw[10];
                printf("nvn_vk_preptime: frames %lld..%lld write-watch questions: %.1f/frame over %.0f pages/frame, ms/frame: GetWriteWatch %.2f, stamp table %.2f | "
                       "textures per frame (finding 145): cluster questions %.1f (written pages found %.1f), own questions %.1f; unchanged by their blocks' stamps %.1f, walked %.1f\n",
                       (long long)frame - 300, (long long)frame, (double)(ww[2] - lw[2]) / 300.0, (double)(ww[3] - lw[3]) / 300.0, (double)(ww[0] - lw[0]) * k, (double)(ww[1] - lw[1]) * k,
                       (double)(ww[4] - lw[4]) / 300.0, (double)(ww[8] - lw[8]) / 300.0, (double)(ww[7] - lw[7]) / 300.0, (double)(ww[5] - lw[5]) / 300.0, (double)(ww[6] - lw[6]) / 300.0);
                memcpy(lw, ww, sizeof lw); }
            {   static LONG64 l[7], l2[2];      /* 5, 6: allocate, update; l2: finding 145's size tables */
                printf("nvn_vk_preptime: frames %lld..%lld buffer sets (set 0) ms/frame: allocate %.2f, update %.2f (their bind and the writes: buffer descriptors) | "
                       "per frame (finding 145): size tables (c2) copied %.0f, kept %.0f; %d update templates\n",
                       (long long)frame - 300, (long long)frame, (double)(g_ptm[11] - l[5]) * k, (double)(g_set0_upd - l[6]) * k,
                       (double)(g_c2k_n[0] - l2[0]) / 300.0, (double)(g_c2k_n[1] - l2[1]) / 300.0, g_ut_n);
                l[5] = g_ptm[11]; l[6] = g_set0_upd; l2[0] = g_c2k_n[0]; l2[1] = g_c2k_n[1];
            }
        }
        {   /* finding 138: the ring's range cache; the polls for finished submissions during a replay (slot_poll) */
            static LONG64 la, lh, lb, lc, ll, lt; static uint32_t lg;
            printf("nvn_vk_ring: frames %lld..%lld per frame: %.0f ranges asked, %.0f from the cache, %.0f KB copied, %.1f cache resets | polls for finished submissions during a replay %.1f (%.3f ms), %.2f submissions landed by them\n",
                   (long long)frame - 300, (long long)frame, (double)(g_rp_asked - la) / 300.0, (double)(g_rp_hits - lh) / 300.0, (double)(g_rp_bytes - lb) / 1024.0 / 300.0, (double)(uint32_t)(R.gen - lg) / 300.0,
                   (double)(g_sp_calls - lc) / 300.0, (double)(g_sp_tk - lt) * 1000.0 / (double)fq.QuadPart / 300.0, (double)(g_sp_landed - ll) / 300.0);
            la = g_rp_asked; lh = g_rp_hits; lb = g_rp_bytes; lg = R.gen; lc = g_sp_calls; ll = g_sp_landed; lt = g_sp_tk;
        }
        if (g_vrc_on > 0) {   /* finding 140: the vertex buffers kept on the GPU */
            static LONG64 l[16];
            double d[16], mb = 1048576.0 * 300.0;
            for (int i = 0; i < 16; i++) { d[i] = (double)(g_vs[i] - l[i]); l[i] = g_vs[i]; }
            printf("nvn_vk_vrc: frames %lld..%lld per frame: streams %.0f from kept buffers (%.2f MB the ring would have copied), %.0f from the ring (%.2f MB asked: watched %.0f / %.2f MB, below %llu bytes %.0f / %.2f MB, not write-watched %.0f / %.2f MB) | "
                   "regions asked %.1f, buffers asked page by page %.1f, found written %.2f | made %.2f (%.3f MB), freed after a write %.2f, unused %.2f, refused %.2f | kept %d buffers, %.1f MB\n",
                   (long long)frame - 300, (long long)frame, d[0] / 300.0, d[1] / mb, (d[2] + d[4] + d[6]) / 300.0, (d[3] + d[5] + d[7]) / mb, d[2] / 300.0, d[3] / mb, (unsigned long long)g_vrc_min,
                   d[4] / 300.0, d[5] / mb, d[6] / 300.0, d[7] / mb, d[8] / 300.0, d[9] / 300.0, d[10] / 300.0, d[11] / 300.0, d[12] / mb, d[13] / 300.0, d[14] / 300.0, d[15] / 300.0,
                   g_vrc_kept, (double)g_vrc_bytes / 1048576.0);
        }
        if (g_tl_n) {
            double q = 1000.0 / (double)fq.QuadPart / (double)g_tl_n;
            printf("nvn_vk_timeline: frames %lld..%lld, %lld frames with fighters, ms after the start of the batch replay: first submission to the GPU %.2f, last (the frame is complete on the GPU's queue) %.2f, present job begins %.2f | per frame %.2f submissions between passes (WT_VK_SPLIT=%d) | the game's fence waits that had to wait: %.2f per frame, %.2f ms each, ending %.2f ms after the batch start\n",
                   (long long)frame - 300, (long long)frame, (long long)g_tl_n, (double)g_tl_sum[0] * q, (double)g_tl_sum[1] * q, (double)g_tl_sum[2] * q, (double)g_splits / (double)g_tl_n, g_split,
                   (double)g_tl_sum[3] / (double)g_tl_n, g_tl_sum[3] ? (double)g_tl_sum[4] * 1000.0 / (double)fq.QuadPart / (double)g_tl_sum[3] : 0.0, g_tl_sum[3] ? (double)g_tl_sum[5] * 1000.0 / (double)fq.QuadPart / (double)g_tl_sum[3] : 0.0);
            memset(g_tl_sum, 0, sizeof g_tl_sum); g_tl_n = 0; g_splits = 0;
        }
        if (g_cb_keep > 0) {
            static LONG64 lh, lf, lfb, ll[5], llb;
            printf("nvn_vk_cbkeep: frames %lld..%lld per frame: %.1f dispatch targets taken from a kept buffer (no copy), %.1f filled from guest memory (%.0f KB), landings: %.2f unused for two batches, %.2f read of an overlapping range, %.2f other extent, %.2f guest-memory command, %.2f the game wrote into the range (%.0f KB copied back; all landings so far %.1f ms of the render thread, the longest %.2f ms; so far %lld through a GPU copy, %lld of them made to finish early, %lld dropped unwritten; %lld ranges read by a draw or dispatch straight from a kept buffer) | kept now %d | write check %s: so far %lld takes of a range that is not write-watched, %lld words the game had changed at a landing (%lld also changed by compute) | WT_VK_CBKEEP=%d: trapped accesses so far: %lld reads, %lld writes (%lld of them by the render thread), %lld ranges that could not be protected\n",
                   (long long)frame - 300, (long long)frame, (double)(g_ck_hits - lh) / 300.0, (double)(g_ck_fills - lf) / 300.0, (double)(g_ck_fill_bytes - lfb) / 300.0 / 1024.0, (double)(g_ck_land[0] - ll[0]) / 300.0, (double)(g_ck_land[1] - ll[1]) / 300.0,
                   (double)(g_ck_land[2] - ll[2]) / 300.0, (double)(g_ck_land[3] - ll[3]) / 300.0, (double)(g_ck_land[4] - ll[4]) / 300.0, (double)(g_ck_land_bytes - llb) / 300.0 / 1024.0, (double)g_ck_land_tk * 1000.0 / (double)fq.QuadPart, (double)g_ck_land_max * 1000.0 / (double)fq.QuadPart, (long long)g_ck_async, (long long)g_ck_async_forced, (long long)g_ck_dropped, (long long)g_ck_drawn, g_cb_nkept, g_cb_ww > 0 ? "on" : "off", (long long)g_ck_unwatched, (long long)g_ck_gwords, (long long)g_ck_conflicts,
                   g_cb_keep, (long long)g_cg_reads, (long long)g_cg_writes, (long long)g_cg_render, (long long)g_ck_guard_fail);
            lh = g_ck_hits; lf = g_ck_fills; lfb = g_ck_fill_bytes; memcpy(ll, g_ck_land, sizeof ll); llb = g_ck_land_bytes;
        }
        { static LONG64 l0, l1; LONG64 n0 = g_sd_n[0], n1 = g_sd_n[1];
          if (n1 != l1) printf("nvn_vk_sync: frames %lld..%lld per frame: %.2f fence reads answered as finished without the job, %.2f of them with compute buffers live or kept or GPU copies in flight (WT_VK_SYNCJOB=1: those wait for the job, as before)\n",
                               (long long)frame - 300, (long long)frame, (double)(n0 - l0) / 300.0, (double)(n1 - l1) / 300.0);
          l0 = n0; l1 = n1; }
        if (g_gpucount > 0) {                      /* [witchtime] issues 132, 133 */
            static LONG64 lc, ld, lf;
            static LONG64 lz, lr, lx, lom, lop, low, lod, los;
            static LONG64 lg, ln;
            printf("nvn_vk_overlap: frames %lld..%lld per frame: %.1f indirect draws read by the GPU (%.1f commands with a count compute wrote, %.2f with records compute wrote; %.2f such records read on the CPU, no index bound), %.2f fell back to the CPU | %.2f batch starts without a wait for the GPU, %.2f reads of a kept buffer that waited for its writer, %.2f kept buffers dropped as overwritten | GPU copies: %.2f made, %.2f ring patches, %.2f settled with a wait, %.2f overwritten, %.2f moved to a side slot\n", (long long)frame - 300, (long long)frame, (double)(g_gc_draws - ld) / 300.0, (double)(g_gc_calls - lc) / 300.0, (double)(g_gr_calls - lg) / 300.0, (double)(g_gr_noext - ln) / 300.0, (double)(g_gc_fallback - lf) / 300.0,
                   (double)(g_cb_lazy_n - lz) / 300.0, (double)(g_cb_ready_waits - lr) / 300.0, (double)(g_ck_discarded - lx) / 300.0, (double)(g_gcp_made - lom) / 300.0, (double)(g_gcp_patches - lop) / 300.0, (double)(g_gcp_waits - low) / 300.0, (double)(g_gcp_dropped - lod) / 300.0, (double)(g_gcp_sides - los) / 300.0);
            lc = g_gc_calls; ld = g_gc_draws; lf = g_gc_fallback; lg = g_gr_calls; ln = g_gr_noext; lz = g_cb_lazy_n; lr = g_cb_ready_waits; lx = g_ck_discarded; lom = g_gcp_made; lop = g_gcp_patches; low = g_gcp_waits; lod = g_gcp_dropped; los = g_gcp_sides;
        }
        {   /* Round 16: the long report every 3000 frames cost the present job 17.5-18.4 ms (runs p16t_bf_g, p16t_zt_g,
             * and the owner's logged sessions: frame 3001 late each time): it now waits for a frame without fighters.
             * WT_VK_REPORT_FIGHT=1: at the frame, as before. */
            static int due, infight = -1;
            if (infight < 0) infight = getenv("WT_VK_REPORT_FIGHT") && atoi(getenv("WT_VK_REPORT_FIGHT"));
            if (frame % 3000 == 0) due = 1;
            if (due && (infight || !g_in_fight)) { m4_report(); due = 0; }
        }
        memcpy(last, g_tm, sizeof last); last_sets = R.sets; last_flush = R.flushes; last_reused = R.sets_reused; last_disp = R.dispatches;
    }
    if (frame % 600 == 0)
        printf("nvn_vk: totals at frame %lld: %lld images made (%lld live, %lld views), %lld uploads (%lld MB), %lld shader modules, %lld pipelines, %lld descriptor sets, %lld command buffers, %lld ring wraps, %lld feedback passes, %lld MB device memory (%lld MB of it in system memory)\n",
               (long long)frame, (long long)R.images, (long long)R.images_live, (long long)R.views, (long long)R.uploads, (long long)(R.upload_bytes >> 20), (long long)R.modules, (long long)R.pipelines, (long long)R.sets,
               (long long)R.flushes, (long long)R.ring_wraps, (long long)R.feedback, (long long)(g_mem_total >> 20), (long long)(g_mem_sys >> 20));
    if (frame % 600 == 0) vmem_report((long long)frame);
    if (frame % 600 == 0 && R.dispatches) {
        LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
        printf("nvn_vk: compute at frame %lld: %lld dispatches, %lld KB copied back to guest memory, draws using a vertex buffer written by compute in the same batch: %lld, copy-backs forced inside a batch: %lld, waits for the GPU before a copy-back: %lld (%.1f ms in all), %lld buffers made; words the guest wrote into a range pending copy-back: %lld (also written by compute: %lld)\n",
               (long long)frame, (long long)R.dispatches, (long long)(R.cb_bytes >> 10), (long long)R.cb_draws, (long long)R.cb_syncs, (long long)R.cb_waits, (double)R.cb_wait_ticks * 1000.0 / (double)fq.QuadPart, (long long)R.cb_made,
               (long long)R.cb_guest_words, (long long)R.cb_conflict_words);
    }
    if (frame % 600 == 0) { printf("nvn_vk: images made per NVN texture format (format:count):"); for (int i = 0; i < 256; i++) if (g_fmt_hist[i]) printf(" 0x%x:%u", i, g_fmt_hist[i]); printf("\n"); }
#undef printf
    rpt_end();
    R.frame_draws = R.frame_skipped = R.frame_clears = 0;
    {   /* Round 17: a present job that took long, in parts (default: 4 ms and more, at most 400 lines a run;
         * WT_VK_PRESENTLOG=<ms>, 0 = off). tp[3] is 0 when no swapchain image could be acquired. */
        static int lim = -1, nl;
        LONG64 t_end = tk();
        if (lim < 0) { const char *e = getenv("WT_VK_PRESENTLOG"); lim = e ? atoi(e) : 4; }
        if (lim > 0 && tp[3] && nl < 400) {
            LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
            double k = 1000.0 / (double)fq.QuadPart;
            if ((double)(t_end - t_present) * k >= (double)lim) {
                nl++;
                printf("nvn_vk_presentlong: frame %lld (%s): present job %.2f ms = barrier and first-run hold %.2f + pictures %.2f + the kept present of the frame before (queue-present) %.2f + acquire %.2f + blit recorded %.2f + its submission %.2f + defer or queue-present %.2f + front end frame end (frame marks, hitch table, log flush, list collect) %.2f + our reports and look-ahead %.2f\n",
                       (long long)frame, g_in_fight ? "fight" : "no fight", (double)(t_end - t_present) * k, (double)(tp[0] - t_present) * k, (double)(tp[1] - tp[0]) * k, (double)(tp[2] - tp[1]) * k,
                       (double)(tp[7] - tp[2]) * k, (double)(tp[3] - tp[7]) * k, (double)(tp[4] - tp[3]) * k, (double)(tp[5] - tp[4]) * k, (double)(tp[6] - tp[5]) * k, (double)(t_end - tp[6]) * k);
            }
        }
    }
}
/* L1 round 2 (pipe, test): save the picture of a window texture without presenting it (WT_SHOT_FIGHT with WT_L1_PIPE) */
void nvn_vk_shot_job(void *arg) {
    PresentJob *j = arg;
    Tex *t = j->win && j->index >= 0 && j->index < j->win->count ? j->win->tex[j->index] : NULL;
    VTex *vt = t && !t->dead ? t->vk : NULL;
    if (j->shot_fight && vt) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sfight_%05d.bmp", dir ? dir : "", dir ? "/" : "", j->shot_fight); save_bmp_vk(path, vt); printf("shot: fight frame %d saved from window texture %d (pipe, not presented again)%c", j->shot_fight, j->index, 10); }
}
const RBackend rb_vk = {"vk", vk_submit, vk_submit_async, vk_present, vk_fence, vk_sync_wait, vk_server_wait, vk_sync_drop, vk_flush, vk_finish, vk_write_texels, vk_read_texels, vk_housekeeping,
                        vk_reset_status, vk_no_grid, vk_idle};

