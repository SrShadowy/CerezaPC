/* [witchtime] issue 119: frame generation.
 * A generated picture is shown between every two frames of the game.
 * Engine module: Vulkan backend pacing and display presentation.
 * Modular budget: <= 450 lines. */
#include "os_sync.h"

enum {
    FG_OFF  = 0,
    FG_FSR  = 1,
    FG_DLSS = 2,
    FG_TEST = 3
};

void nvn_front_post_fg_flush(void);
double display_refresh_hz(void);

static struct {
    FImg out;
    FImg hud;
    int w;
    int h;
    VkFormat fmt;
    Tex *win;
    LONG64 win_frame;
    LONG64 hud_frame;
    int win_draws;
    int said;
    LONG64 scene_frame;
    int scene_w;
    int scene_h;
    int scene_reset;
    uint64_t id;
    LONG64 last;
    LONG64 runs;
    LONG64 shown;
    LONG64 t_prev;
    LONG64 half;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE cv;
    HANDLE thread;
    LONG64 due;
    int armed;
} G;

static int fg_mode(void) {
    return gfx_options()->frame_gen;
}

static int fg_hud_on(void) {
    static int e = -2;
    if (e == -2) {
        const char *s = getenv("WT_FG_HUD");
        e = s ? atoi(s) != 0 : -1;
    }
    return e >= 0 ? e : !gfx_options()->frame_gen_no_hud;
}

static void fg_copy(VTex *from, VTex *to) {
    VkImageCopy c;
    memset(&c, 0, sizeof c);
    c.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    c.srcSubresource.layerCount = 1;
    c.dstSubresource = c.srcSubresource;
    c.extent.width = (uint32_t)from->w;
    c.extent.height = (uint32_t)from->h;
    c.extent.depth = 1;

    pass_end();
    vt_layout(from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vt_layout(to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cmd_begin();
    vkCmdCopyImage(R.cmd, from->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   to->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
}

static void fg_draw(VStage *fs) {
    static int log = -1;
    Tex *c = R.ncol ? R.col[0].tex : NULL;
    if (!gfx_options()->frame_gen || !c || F.ran != F.frame || !wintex_is(c) || c->dead || !c->vk) {
        return;
    }
    if (G.win_frame != F.frame || G.win != c) {
        G.win_frame = F.frame;
        G.win = c;
        G.win_draws = 0;
    }
    if (log < 0) {
        const char *e = getenv("WT_FG_HUDLOG");
        log = e ? atoi(e) : 0;
    }
    if (log > 0 && G.win_draws < 6) {
        printf("nvn_vk_fg: hudlog: frame %lld, draw %d: fragment stage %u (%d samplers)\n",
               (long long)F.frame, G.win_draws, fs ? fs->id : 0u, fs ? fs->nsmp : 0);
        if (G.win_draws == 5) log--;
    }
    if (G.win_draws++ != 1) return;
    VTex *vt = c->vk;
    if (!G.hud.vt || G.w != vt->w || G.h != vt->h || G.fmt != vt->fmt || vt->samples != 1) {
        return;
    }
    fg_copy(vt, G.hud.vt);
    G.hud_frame = F.frame;
}

static void fg_say(int bit, const char *why) {
    if (!(G.said >> bit & 1)) {
        G.said |= 1 << bit;
        printf("nvn_vk_fg: no generated picture: %s\n", why);
    }
}

static void fg_camera(float *zn, float *zf, float *fov) {
    float q = -F.k.deviceToViewDepth[0];
    *zn = (q != 0.0f) ? (F.k.deviceToViewDepth[1] / q) : 0.1f;
    *zf = (1.0f + q != 0.0f) ? (q * (*zn) / (1.0f + q)) : 5000.0f;
    if (!(*zn > 0.0f) || !(*zf > *zn)) {
        *zn = 0.1f;
        *zf = 5000.0f;
    }
    *fov = 2.0f * atanf(F.k.deviceToViewDepth[3]);
}

#ifdef _WIN32
#include "third_party/ffx_api/framegeneration/include/ffx_framegeneration.h"

static struct {
    int ok;
    ffxContext c;
    struct ffxCreateContextDescFrameGeneration cd;
    struct ffxCreateContextDescFrameGenerationVersion ver;
    struct ffxCreateBackendVKDesc vk;
    int dw, dh, rw, rh;
    VkFormat fmt;
    LONG64 prep;
} GA;

static void fga_off(const char *why, unsigned r) {
    if (GA.ok >= 0) {
        if (r) printf("nvn_vk_fg: FSR frame generation is off: %s (result %u)\n", why, r);
        else printf("nvn_vk_fg: FSR frame generation is off: %s\n", why);
    }
    GA.ok = -1;
}

static void fga_msg(uint32_t type, const wchar_t *m) {
    static int n = 0;
    if (n++ < 32) {
        printf("nvn_vk_fg: AMD %s: %ls\n", type ? "warning" : "error", m);
    }
}

static int fga_context(int rw, int rh) {
    if (GA.ok < 0 || !G.w) return 0;
    if (GA.c && GA.dw == G.w && GA.dh == G.h && GA.fmt == G.fmt && rw <= GA.rw && rh <= GA.rh) {
        return 1;
    }
    if (!GA.ok) {
        const char *why = fsr4_load();
        if (why) { fga_off(why, 0); return 0; }
        if (!fsr4_file(A4.dir, L"amd_fidelityfx_framegeneration_vk.dll")) {
            fga_off("amd_fidelityfx_framegeneration_vk.dll missing", 0);
            return 0;
        }
    }
    if (GA.c) {
        vkDeviceWaitIdle(V.device);
        A4.destroy(&GA.c, NULL);
        GA.c = NULL;
    }
    struct FfxApiResource probe;
    int bad = 0;
    VTex pv;
    memset(&pv, 0, sizeof pv);
    pv.fmt = G.fmt;
    probe = fsr4_res(&pv, 0, &bad);
    if (bad) {
        fga_off("window picture format unsupported by AMD", (unsigned)bad);
        return 0;
    }
    memset(&GA.cd, 0, sizeof GA.cd);
    memset(&GA.ver, 0, sizeof GA.ver);
    memset(&GA.vk, 0, sizeof GA.vk);
    GA.cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    GA.cd.header.pNext = &GA.ver.header;
    GA.cd.flags = 0;
    GA.cd.displaySize.width = (uint32_t)G.w;
    GA.cd.displaySize.height = (uint32_t)G.h;
    if (rw < GA.rw) rw = GA.rw;
    if (rh < GA.rh) rh = GA.rh;
    GA.cd.maxRenderSize.width = (uint32_t)rw;
    GA.cd.maxRenderSize.height = (uint32_t)rh;
    GA.cd.backBufferFormat = probe.description.format;
    GA.ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
    GA.ver.header.pNext = &GA.vk.header;
    GA.ver.version = FFX_FRAMEGENERATION_VERSION;
    GA.vk.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    GA.vk.deviceContext.vkDevice = V.device;
    GA.vk.deviceContext.vkPhysicalDevice = V.gpu;
    GA.vk.deviceContext.vkDeviceProcAddr = vkGetDeviceProcAddr;
    ffxReturnCode_t r = A4.create(&GA.c, &GA.cd.header, NULL);
    if (r != FFX_API_RETURN_OK || !GA.c) {
        GA.c = NULL;
        fga_off("AMD frame generation context creation failed", r);
        return 0;
    }
    struct ffxConfigureDescGlobalDebug dbg;
    memset(&dbg, 0, sizeof dbg);
    dbg.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG;
    dbg.effectId = FFX_API_EFFECT_ID_FRAMEGENERATION;
    dbg.fpMessage = fga_msg;
    dbg.debugLevel = FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_WARNINGS;
    A4.configure(NULL, &dbg.header);
    GA.ok = 1;
    GA.dw = G.w;
    GA.dh = G.h;
    GA.fmt = G.fmt;
    GA.rw = rw;
    GA.rh = rh;
    GA.prep = 0;
    return 1;
}

static void fga_shutdown(void) {
    if (GA.c) {
        vkDeviceWaitIdle(V.device);
        A4.destroy(&GA.c, NULL);
        GA.c = NULL;
    }
}
static void fgd_shutdown(void) {}
#else
static void fga_prepare(VTex *vd, int w, int h, int reset) {
    (void)vd; (void)w; (void)h; (void)reset;
}

static int fga_run(VTex *vt, VTex *out, int reset) {
    (void)vt; (void)out; (void)reset;
    fg_say(8, "AMD ships its frame generation DLLs for Windows only");
    return 0;
}

static int fgd_run(Tex *t, VTex *vt, VTex *out, int reset) {
    (void)t; (void)vt; (void)out; (void)reset;
    fg_say(9, "DLSS frame generation available on Windows only");
    return 0;
}

static void fga_shutdown(void) {}
static void fgd_shutdown(void) {}
#endif

static void fg_scene(VTex *vd, int w, int h, int reset) {
    if (!fg_mode()) return;
    G.scene_frame = F.frame;
    G.scene_w = w;
    G.scene_h = h;
    G.scene_reset = reset;
#ifdef _WIN32
    if (fg_mode() == FG_FSR) fga_prepare(vd, w, h, reset);
#endif
}

static DWORD WINAPI fg_timer(LPVOID arg) {
    (void)arg;
    LARGE_INTEGER fq;
    QueryPerformanceFrequency(&fq);
    for (;;) {
        EnterCriticalSection(&G.lock);
        while (!G.armed) {
            SleepConditionVariableCS(&G.cv, &G.lock, INFINITE);
        }
        LONG64 due = G.due;
        G.armed = 0;
        LeaveCriticalSection(&G.lock);
        for (;;) {
            LONG64 left = due - tk();
            if (left <= 0) break;
            DWORD ms = (DWORD)(left * 1000 / fq.QuadPart);
            Sleep(ms > 1 ? ms - 1 : 0);
        }
        nvn_front_post_fg_flush();
    }
    return 0;
}

static void fg_arm(void) {
    if (!G.thread) {
        InitializeCriticalSection(&G.lock);
        InitializeConditionVariable(&G.cv);
        G.thread = CreateThread(NULL, 0, fg_timer, NULL, 0, NULL);
    }
    EnterCriticalSection(&G.lock);
    G.due = tk() + G.half;
    G.armed = 1;
    LeaveCriticalSection(&G.lock);
    WakeConditionVariable(&G.cv);
    G.shown++;
}

static VTex *fg_make(Tex *t, VTex *vt, LONG64 now) {
    int mode = fg_mode();
    LARGE_INTEGER fq;
    QueryPerformanceFrequency(&fq);
    {
        LONG64 d = G.t_prev ? now - G.t_prev : fq.QuadPart / 60;
        if (d < fq.QuadPart / 240) d = fq.QuadPart / 240;
        if (d > fq.QuadPart / 20) d = fq.QuadPart / 20;
        G.half = d / 2;
        G.t_prev = now;
    }
    if (!mode) {
        if (G.out.vt) {
            vt_garbage(G.out.vt);
            vt_garbage(G.hud.vt);
            memset(&G.out, 0, sizeof G.out);
            memset(&G.hud, 0, sizeof G.hud);
            G.w = 0;
        }
        return NULL;
    }
    if (G.w != vt->w || G.h != vt->h || G.fmt != vt->fmt || !G.out.vt) {
        if (G.out.vt) {
            vt_garbage(G.out.vt);
            vt_garbage(G.hud.vt);
        }
        memset(&G.out, 0, sizeof G.out);
        memset(&G.hud, 0, sizeof G.hud);
        cmd_begin();
        fsr_img(&G.hud, vt->fmt, vt->w, vt->h, 1, 0);
        G.hud.vt->layout = VK_IMAGE_LAYOUT_GENERAL;
        G.hud_frame = 0;
        fsr_img(&G.out, vt->fmt, vt->w, vt->h, 1, 2 | (fmt_supported(vt->fmt, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) ? 1 : 0));
        G.out.vt->storage &= 1;
        G.out.vt->layout = VK_IMAGE_LAYOUT_GENERAL;
        G.w = vt->w;
        G.h = vt->h;
        G.fmt = vt->fmt;
        G.last = 0;
    }
    if (mode != FG_TEST && G.scene_frame != F.frame - 1) return NULL;
    if (mode != FG_TEST && !gfx_options()->upscaler) {
        fg_say(0, "requires active upscaler for motion vectors");
        return NULL;
    }
    {
        double hz = display_refresh_hz();
        if ((V.mode == VK_PRESENT_MODE_FIFO_KHR || V.mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR)
            && hz > 0.0 && hz < 1.9 * (double)fq.QuadPart / (double)(2 * G.half)) {
            fg_say(1, "display refresh rate lower than twice game frame rate");
            return NULL;
        }
    }
    VTex *out = G.out.vt;
    int reset = (G.last != F.frame - 1 || G.scene_reset);
    int ok = 0;
    cmd_begin();
    if (G.hud_frame != F.frame - 1) {
        fg_copy(vt, G.hud.vt);
    }
    if (mode == FG_TEST) {
        fg_copy(vt, out);
        ok = 1;
    } else {
        ok = (mode == FG_FSR) ? fga_run(vt, out, reset) : fgd_run(t, vt, out, reset);
    }
    if (!ok) return NULL;

    out->rs = vt->rs;
    out->sx = vt->sx;
    out->sy = vt->sy;
    G.last = F.frame;
    G.runs++;
    return out;
}

static void fg_shutdown(void) {
    fga_shutdown();
    fgd_shutdown();
}
