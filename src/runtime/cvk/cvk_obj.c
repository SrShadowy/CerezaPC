/*
 * CerezaPC cvk — NVN device, queue, window, sync, program and descriptor-pool objects.
 * Linux First: POSIX / C11. Budget: <= 350 lines (domain module).
 *
 * Execution is synchronous: nvnQueueSubmitCommands replays the command lists on the calling thread (cvk_exec.c) and
 * waits for the GPU, so every fence and sync the game asks about is already signalled.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_sh.h"

static void o_nop(Ctx *c) { (void)c; }
static void o_one(Ctx *c) { RET(1); }

/* ---- device: handles are (texture id | sampler id << 20), as the game's shaders read them from c2 */
static uint64_t g_device;
static void dev_initialize(Ctx *c) { nvn_hnew(A0, CVK_K_DEV, 8); g_device = A0; RET(1); }
uint64_t cvk_device_guest(void) { return g_device; }
static void dev_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)((uint32_t)A1 | (uint32_t)A2 << 20) | 0x100000000ull); }
static void dev_texel_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_image_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1); }
static void dev_sep_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_sep_smp_handle(Ctx *c) { RET((uint64_t)(int64_t)((int32_t)(uint32_t)A1 << 20)); }
static int g_origin_mode, g_depth_mode;
static void dev_origin_mode(Ctx *c) { g_origin_mode = (int)A1; LOG_I("CVK", "window origin mode %d", g_origin_mode); }
static void dev_depth_mode(Ctx *c) { g_depth_mode = (int)A1; LOG_I("CVK", "depth mode %d", g_depth_mode); }
static void dev_get_origin_mode(Ctx *c) { RET(g_origin_mode); }
static void dev_get_depth_mode(Ctx *c) { RET(g_depth_mode); }
int cvk_depth_mode(void) { return g_depth_mode; }

/* ---- texture and sampler pools: our own id -> object tables (no Maxwell descriptors) */
static uint64_t pool_base(uint64_t pool, uint64_t offset) {
    uint64_t mem = 0, size = 0;
    if (pool >= 0x1000 && nvn_pool_range(pool, &mem, &size)) return mem + offset;
    return offset;
}

static void tpool_initialize(Ctx *c) {
    CvkTexPool *p = nvn_hnew(A0, CVK_K_TPOOL, sizeof *p);
    p->mem = pool_base(A1, A2);
    p->pool = A1;
    p->offset = A2;
    p->count = (uint32_t)A3;
    p->tex = calloc(p->count ? p->count : 1, sizeof *p->tex);
    p->view = calloc(p->count ? p->count : 1, sizeof *p->view);
    RET(1);
}

static void tpool_register(Ctx *c) {                     /* (pool, id, texture, view) */
    CvkTexPool *p = nvn_hobj(A0, CVK_K_TPOOL);
    uint32_t id = (uint32_t)A1;
    if (!p || id >= p->count) return;
    p->tex[id] = cvk_tex_of(A2);
    memset(&p->view[id], 0, sizeof p->view[id]);
    if (A3 >= 0x1000) p->view[id] = *(const NvnVkTexView *)(uintptr_t)A3;
    cvk_diag_texture(p->tex[id], A3 >= 0x1000 ? &p->view[id] : NULL);
}

static void spool_initialize(Ctx *c) {
    CvkSmpPool *p = nvn_hnew(A0, CVK_K_SPOOL, sizeof *p);
    p->mem = pool_base(A1, A2);
    p->pool = A1;
    p->offset = A2;
    p->count = (uint32_t)A3;
    p->params = calloc(p->count ? p->count : 1, sizeof *p->params);
    p->vk = calloc(p->count ? p->count : 1, sizeof *p->vk);
    RET(1);
}

static void spool_register(Ctx *c) {                     /* (pool, id, sampler or sampler builder: NvnVkSamplerParams) */
    CvkSmpPool *p = nvn_hobj(A0, CVK_K_SPOOL);
    uint32_t id = (uint32_t)A1;
    if (!p || id >= p->count || A2 < 0x1000) return;
    memcpy(p->params[id], (const void *)(uintptr_t)A2, sizeof p->params[id]);
    p->vk[id] = cvk_sampler((const NvnVkSamplerParams *)(uintptr_t)A2);
}

static void queue_initialize(Ctx *c) { nvn_hnew(A0, CVK_K_QUEUE, 8); RET(1); }

static void queue_submit(Ctx *c) {                       /* (queue, count, const NVNcommandHandle *) */
    int n = (int)A1;
    for (int i = 0; i < n && A2 >= 0x1000; i++) {
        CvkCmdBuf *cb = cvk_cmd_of(rd64(A2 + (uint64_t)i * 8));
        if (cb) cvk_exec_submit(cb);
    }
}

static void queue_finish(Ctx *c) {
    (void)c;
    double t0 = cvk_now_ms();
    cvk_swap_flush();
    double t1 = cvk_now_ms();
    cvk_exec_drain();                                    /* what the pending submit wrote back in guest memory */
    cvk_stall_add(CVK_STALL_FLUSH, t1 - t0);
    cvk_stall_add(CVK_STALL_DRAIN, cvk_now_ms() - t1);
    pthread_mutex_lock(&g_cvk.lock);
    vkQueueWaitIdle(g_cvk.queue);
    pthread_mutex_unlock(&g_cvk.lock);
}

static void queue_present(Ctx *c) {                      /* (queue, window, texture index) */
    CvkWindow *w = nvn_hobj(A1, CVK_K_WIN);
    int i = (int)A2;
    display_present_plan(1);
    if (w && i >= 0 && i < w->count && w->tex[i]) {
        double t0 = cvk_now_ms();
        cvk_swap_flush();
        double t1 = cvk_now_ms();
        pthread_mutex_lock(&g_cvk.lock);
        cvk_swap_present(w->tex[i]);
        cvk_diag_present(w->tex[i]);
        pthread_mutex_unlock(&g_cvk.lock);
        double t2 = cvk_now_ms();
        cvk_stall_add(CVK_STALL_FLUSH, t1 - t0);
        cvk_stall_add(CVK_STALL_PRESENT, t2 - t1);
        cvk_stall_frame();
        if (w->count <= 1) cvk_swap_flush();
    }
    double tp0 = cvk_now_ms();
    display_pace();
    cvk_stall_add(CVK_STALL_PACE, cvk_now_ms() - tp0);
    display_present_done(0);
}

static void winb_defaults(Ctx *c) { memset((void *)(uintptr_t)A0, 0, 0x40); }

static void winb_textures(Ctx *c) {                      /* (builder, count, NVNtexture *const *) */
    int n = (int)A1 < 8 ? (int)A1 : 8;
    wr8(A0, (uint8_t)n);
    for (int i = 0; i < n && A2 >= 0x1000; i++) wr64(A0 + 8 + (uint64_t)i * 8, rd64(A2 + (uint64_t)i * 8));
}

static void win_initialize(Ctx *c) {                     /* (window, builder) */
    CvkWindow *w = nvn_hnew(A0, CVK_K_WIN, sizeof *w);
    int n = (int)(rd32(A1) & 0xff);
    w->count = n <= 8 ? n : 0;
    w->interval = rd8(A1 + 4);
    display_set_interval(w->interval);
    for (int i = 0; i < w->count; i++) w->tex[i] = cvk_tex_of(rd64(A1 + 8 + (uint64_t)i * 8));
    if (w->count && w->tex[0]) cvk_scale_screen(w->tex[0]->width, w->tex[0]->height);   /* what resolution_scale scales */
    RET(1);
}

static uint64_t g_window_sync;
static void win_acquire(Ctx *c) {                        /* (window, sync, int *index) */
    CvkWindow *w = nvn_hobj(A0, CVK_K_WIN);
    if (w && c->x[2] >= 0x1000) {
        wr32(c->x[2], (uint32_t)w->active);
        w->active = (w->active + 1) % (w->count ? w->count : 1);
    }
    g_window_sync = A1;
    display_clock_sample(c->x[2]);
    RET(0);
}

static void win_set_interval(Ctx *c) { display_set_interval((int)A1); }
static void win_get_interval(Ctx *c) { CvkWindow *w = nvn_hobj(A0, CVK_K_WIN); RET(w ? w->interval : 1); }
static void win_get_count(Ctx *c) { CvkWindow *w = nvn_hobj(A0, CVK_K_WIN); RET(w ? w->count : 1); }

static void win_set_crop(Ctx *c) {
    CvkWindow *w = nvn_hobj(A0, CVK_K_WIN);
    if (!w) return;
    for (int i = 0; i < 4; i++) w->crop[i] = (int)c->x[1 + i];
}

static void win_get_crop(Ctx *c) {
    CvkWindow *w = nvn_hobj(A0, CVK_K_WIN);
    if (!w || A1 < 0x1000) return;
    for (int i = 0; i < 4; i++) wr32(A1 + (uint64_t)i * 4, (uint32_t)w->crop[i]);
}

/* ---- sync: a submit may still run on the GPU (cvk_exec.c CVK_ASYNC): waiting on a sync finishes it, so what the game
 * reads after the wait is there; the window's sync paces to the display */
static void sync_initialize(Ctx *c) { nvn_hnew(A0, CVK_K_SYNC, 8); RET(1); }
static void sync_wait(Ctx *c) {
    double t0 = cvk_now_ms();
    if (A0 && A0 == g_window_sync) {
        display_wait_refresh();
        cvk_stall_add(CVK_STALL_PACE, cvk_now_ms() - t0);
    } else {
        cvk_exec_drain();
        cvk_stall_add(CVK_STALL_DRAIN, cvk_now_ms() - t0);
    }
    RET(0);
}

static void prog_initialize(Ctx *c) { nvn_hnew(A0, CVK_K_PROG, sizeof(CvkProgram)); RET(1); }

static void prog_set(Ctx *c, uint64_t stride) {          /* (program, count, NVNshaderData *) */
    CvkProgram *p = nvn_hobj(A0, CVK_K_PROG);
    if (!p) p = nvn_hnew(A0, CVK_K_PROG, sizeof(CvkProgram));
    memset(p->st, 0, sizeof p->st);                      /* SetShaders replaces every stage of the program */
    for (int i = 0; i < (int)A1 && i < 6 && A2 >= 0x1000; i++) {
        uint64_t data = rd64(A2 + (uint64_t)i * stride), ctl = rd64(A2 + (uint64_t)i * stride + 8);
        if (!ctl || rd32(ctl) != 0x98761234u) continue;   /* NVN shader control section magic */
        uint32_t stage = rd32(ctl + 0x714);
        if (stage >= 6) continue;
        CvkStage *s = &p->st[stage];
        memset(s, 0, sizeof *s);
        s->code_size = rd32(ctl + 0x6f8);
        uint32_t csize = rd32(ctl + 0x6fc), coff = rd32(ctl + 0x700);
        if (stage == 5) {
            uint32_t off = rd32(ctl + 0x708);
            s->code = data ? data + (off < (1u << 20) ? off : 0) : 0;
            for (int k = 0; k < 3; k++) s->local[k] = rd32(ctl + 0x748 + (uint64_t)k * 4);
            s->smem = rd32(ctl + 0x754);
            s->lmem = rd32(ctl + 0x758);
        } else {
            s->code = (data && rd32(data) == 0x12345678u) ? data + 0x30 : data;
            for (int k = 0; k < 4 && stage == 4; k++) s->tess[k] = rd32(ctl + 0x738 + (uint64_t)k * 4);   /* GLSLC tess info */
        }
        s->cdata = (data && csize && coff < (4u << 20)) ? data + coff : 0;
        s->cdata_size = csize < (1u << 20) ? csize : 0;
        s->valid = s->code != 0;
    }
    cvk_shq_submit(p);                                   /* the stages are made by the shader workers (cvk_shq.c) */
    RET(1);
}
static void prog_set_shaders(Ctx *c) { prog_set(c, 16); }
static void prog_set_shaders_ext(Ctx *c) { prog_set(c, 24); }

ImportFn cvk_pick_obj(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnDeviceInitialize", dev_initialize}, {"nvnDeviceGetTextureHandle", dev_tex_handle},
        {"nvnDeviceGetTexelFetchHandle", dev_texel_handle}, {"nvnDeviceGetImageHandle", dev_image_handle},
        {"nvnDeviceGetSeparateTextureHandle", dev_sep_tex_handle}, {"nvnDeviceGetSeparateSamplerHandle", dev_sep_smp_handle},
        {"nvnDeviceSetWindowOriginMode", dev_origin_mode}, {"nvnDeviceSetDepthMode", dev_depth_mode},
        {"nvnDeviceRegisterFastClearColor", o_nop}, {"nvnDeviceRegisterFastClearDepth", o_nop},
        {"nvnTexturePoolInitialize", tpool_initialize}, {"nvnTexturePoolRegisterTexture", tpool_register},
        {"nvnTexturePoolRegisterImage", tpool_register}, {"nvnTexturePoolSetDebugLabel", o_nop},
        {"nvnSamplerPoolInitialize", spool_initialize}, {"nvnSamplerPoolRegisterSampler", spool_register},
        {"nvnSamplerPoolRegisterSamplerBuilder", spool_register}, {"nvnSamplerPoolSetDebugLabel", o_nop},
        {"nvnQueueInitialize", queue_initialize}, {"nvnQueueSubmitCommands", queue_submit},
        {"nvnQueuePresentTexture", queue_present}, {"nvnQueueFlush", o_nop}, {"nvnQueueFinish", queue_finish},
        {"nvnQueueFenceSync", o_one}, {"nvnQueueWaitSync", o_nop},
        {"nvnWindowBuilderSetDefaults", winb_defaults}, {"nvnWindowBuilderSetDevice", o_nop},
        {"nvnWindowBuilderSetTextures", winb_textures}, {"nvnWindowInitialize", win_initialize},
        {"nvnWindowFinalize", o_nop}, {"nvnWindowAcquireTexture", win_acquire},
        {"nvnWindowSetPresentInterval", win_set_interval}, {"nvnWindowGetPresentInterval", win_get_interval},
        {"nvnWindowGetNumTextures", win_get_count}, {"nvnWindowGetNumActiveTextures", win_get_count},
        {"nvnWindowSetCrop", win_set_crop}, {"nvnWindowGetCrop", win_get_crop},
        {"nvnSyncInitialize", sync_initialize}, {"nvnSyncFinalize", o_nop}, {"nvnSyncWait", sync_wait},
        {"nvnProgramInitialize", prog_initialize}, {"nvnProgramSetShaders", prog_set_shaders},
        {"nvnProgramSetShadersExt", prog_set_shaders_ext}, {"nvnProgramFinalize", o_nop},
        {"nvnDeviceGetWindowOriginMode", dev_get_origin_mode}, {"nvnDeviceGetDepthMode", dev_get_depth_mode},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
