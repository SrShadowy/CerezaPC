/*
 * CerezaPC NVN Vulkan 1.3 Backend — ABI Bridge & Function Dispatcher
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_ctx.h"
#include "nvn_vk_state.h"
#include "nvn_sdk.h"
#include "cereza_log.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define RET(v) (c->x[0] = (uint64_t)(v))

static void *hobj(uint64_t g, uint32_t kind) {
    return (g >= 0x1000 && rd32(g + 8) == kind) ? (void *)(uintptr_t)rd64(g) : NULL;
}

static void *hnew(uint64_t g, uint32_t kind, size_t size) {
    void *p = calloc(1, size);
    wr64(g, (uint64_t)(uintptr_t)p);
    wr32(g + 8, kind);
    return p;
}

static void n_nop(Ctx *c) { (void)c; }
static void n_one(Ctx *c) { RET(1); }
static void n_zero(Ctx *c) { RET(0); }

/* Device */
static void dev_init(Ctx *c) { hnew(A0, K_NVN_DEV, 8); RET(1); }
static void dev_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)((uint32_t)A1 | (uint32_t)A2 << 20) | 0x100000000ull); }
static void dev_texel_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_img_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1); }
static void dev_sep_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_sep_smp_handle(Ctx *c) { RET((uint64_t)(int64_t)((int32_t)(uint32_t)A1 << 20)); }

/* Textures */
static void tex_init(Ctx *c) {
    NvnVkTexture *t = hnew(A0, K_NVN_TEX, sizeof(NvnVkTexture));
    NvnVkTexBuilder *b = (NvnVkTexBuilder *)(uintptr_t)A1;
    t->flags = b->flags;
    t->target = b->target;
    t->width = b->width;
    t->height = b->height;
    t->depth = b->depth;
    t->levels = b->levels;
    t->format = b->format;
    t->pool = b->pool;
    t->offset = b->offset;

    /* Locate memory pool guest storage */
    uint64_t pool_mem = rd64(t->pool);
    if (pool_mem) {
        t->guest_mem = (uint8_t *)(uintptr_t)(pool_mem + t->offset);
    }

    nvn_vk_tex_init(t);
    if (t->guest_mem) {
        nvn_vk_tex_upload(t);
    }
    RET(1);
}

static void tex_get_w(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->width : 0); }
static void tex_get_h(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->height : 0); }
static void tex_get_flags(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->flags : 0); }
static void tex_get_target(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->target : 0); }
static void tex_get_format(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->format : 0); }
static void tex_get_depth(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->depth : 0); }
static void tex_get_levels(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->levels : 0); }
static void tex_get_offset(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->offset : 0); }
static void tex_get_pool(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? t->pool : 0); }
static void tex_get_samples(Ctx *c) { RET(1); }
static void tex_get_dsmode(Ctx *c) { RET(0); }
static void tex_get_stride(Ctx *c) { RET(0); }
static void tex_get_addr(Ctx *c) { NvnVkTexture *t = hobj(A0, K_NVN_TEX); RET(t ? (uint64_t)(uintptr_t)t->guest_mem : 0); }
static void tex_get_storage_size(Ctx *c) {
    NvnVkTexture *t = hobj(A0, K_NVN_TEX);
    if (!t) { RET(0); return; }
    NvnSdkTexBuilder r;
    memset(&r, 0, sizeof(r));
    r.flags = t->flags;
    r.target = t->target;
    r.width = t->width;
    r.height = t->height;
    r.depth = t->depth;
    r.levels = t->levels;
    r.format = t->format;
    uint32_t v = 0;
    nvn_sdk_tex_storage_size(c, &r, &v);
    RET(v);
}

extern void display_present_plan(int vulkan);
extern void display_present_done(int fight);
extern void display_pace(void);
extern int display_wait_refresh(void);
extern void display_clock_sample(uint64_t index_ptr);
extern void display_set_interval(int n);

static uint64_t g_window_sync = 0;
static volatile long long g_frame_counter = 0;

/* Queue */
static void queue_init(Ctx *c) { hnew(A0, K_NVN_QUEUE, 8); RET(1); }
static void queue_submit(Ctx *c) {
    int count = (int)A1;
    uint64_t handles_ptr = A2;
    for (int i = 0; i < count; i++) {
        uint64_t h = rd64(handles_ptr + (uint64_t)i * 8);
        NvnVkCmdBuf *cmd = hobj(h, K_NVN_CMD);
        if (cmd) nvn_vk_cmd_submit(cmd);
    }
}
static void queue_present(Ctx *c) {
    NvnVkWindow *w = hobj(A1, K_NVN_WIN);
    display_present_plan(1);
    if (w) nvn_vk_present_texture(w, (int)A2);
    display_pace();
    display_present_done(0);
    g_frame_counter++;
}
static void queue_flush(Ctx *c) {
    (void)c;
    if (g_nvn_vk.graphics_queue) vkQueueWaitIdle(g_nvn_vk.graphics_queue);
}

/* Window */
static void win_builder_defaults(Ctx *c) { memset((void *)(uintptr_t)A0, 0, 0x40); }
static void win_builder_textures(Ctx *c) {
    int n = (int)A1 < 6 ? (int)A1 : 6;
    wr8(A0, (uint8_t)n);
    for (int i = 0; i < n; i++) wr64(A0 + 8 + (uint64_t)i * 8, rd64(A2 + (uint64_t)i * 8));
}
static void win_init(Ctx *c) {
    NvnVkWindow *w = hnew(A0, K_NVN_WIN, sizeof(NvnVkWindow));
    uint64_t b = A1;
    w->count = (int)(rd32(b) & 0xff) <= 6 ? (int)(rd32(b) & 0xff) : 0;
    w->interval = rd8(b + 4);
    display_set_interval(w->interval);
    for (int i = 0; i < w->count; i++) {
        uint64_t tex_guest = rd64(b + 8 + (uint64_t)i * 8);
        w->textures[i] = hobj(tex_guest, K_NVN_TEX);
    }
    printf("nvn_vk: window initialized with %d textures\n", w->count);
    RET(1);
}
static void win_acquire(Ctx *c) {
    NvnVkWindow *w = hobj(A0, K_NVN_WIN);
    if (w && c->x[2]) {
        int idx = w->active_index;
        w->active_index = (w->active_index + 1) % (w->count ? w->count : 1);
        wr32(c->x[2], (uint32_t)idx);
    }
    g_window_sync = A1;
    display_clock_sample(c->x[2]);
    RET(0);
}
static void win_set_interval(Ctx *c) { display_set_interval((int)A1); }
static void win_set_crop(Ctx *c) { (void)c; }

/* Sync */
static void sync_init(Ctx *c) { hnew(A0, K_NVN_SYNC, 8); RET(1); }
static void sync_wait(Ctx *c) {
    if (A0 && A0 == g_window_sync) {
        display_wait_refresh();
    }
    RET(0);
}

/* Helpers for pcmenu & external queries */
int cvk_swap_present_menu(void);                           /* cvk_swap.c */
/* pcmenu.c's menu thread, about 60 times a second while the PC menu is open: the game is held and presents nothing, so the
 * engine (cvk) presents the panel itself. The hint and the first-start screen go with the game's own presents. */
int nvn_front_post_pcmenu(void) { return cvk_swap_present_menu(); }
int nvn_vk_hdr_on(void) { return 0; }
unsigned long nvn_front_present_tid(void) { return 0; }
void nvn_front_post_present_flush(void) {}
int nvn_vk_prepare_shaders(const char *arg) { (void)arg; return 0; }
void nvn_front_pool_made(uint64_t memory, uint64_t size) { (void)memory; (void)size; }
long long nvn_front_frame_next(void) { return g_frame_counter; }
void nvn_front_shot_step(int step) { (void)step; }
void nvn_front_shot_fight(int fight) { (void)fight; }
void nvn_l1_report(FILE *out) { (void)out; }
void nvn_pf_pace(int64_t ticks) { (void)ticks; }
void nvn_vk_selftest_hook(void) {}

/* Dispatch table */
ImportFn nvn_vk_pick(const char *name) {
    ImportFn sfn = nvn_vk_pick_state(name);
    if (sfn) return sfn;
    ImportFn bfn = nvn_vk_pick_builder(name);
    if (bfn) return bfn;
    ImportFn cfn = nvn_vk_pick_cmd(name);
    if (cfn) return cfn;

    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnDeviceInitialize", dev_init},
        {"nvnDeviceGetTextureHandle", dev_tex_handle},
        {"nvnDeviceGetTexelFetchHandle", dev_texel_handle},
        {"nvnDeviceGetImageHandle", dev_img_handle},
        {"nvnDeviceGetSeparateTextureHandle", dev_sep_tex_handle},
        {"nvnDeviceGetSeparateSamplerHandle", dev_sep_smp_handle},
        {"nvnDeviceSetWindowOriginMode", n_nop},
        {"nvnDeviceSetDepthMode", n_nop},
        {"nvnDeviceRegisterFastClearColor", n_nop},
        {"nvnDeviceRegisterFastClearDepth", n_nop},
        {"nvnTextureInitialize", tex_init},
        {"nvnTextureGetWidth", tex_get_w},
        {"nvnTextureGetHeight", tex_get_h},
        {"nvnTextureGetStorageSize", tex_get_storage_size},
        {"nvnTextureGetFlags", tex_get_flags},
        {"nvnTextureGetTarget", tex_get_target},
        {"nvnTextureGetFormat", tex_get_format},
        {"nvnTextureGetDepth", tex_get_depth},
        {"nvnTextureGetLevels", tex_get_levels},
        {"nvnTextureGetMemoryOffset", tex_get_offset},
        {"nvnTextureGetMemoryPool", tex_get_pool},
        {"nvnTextureGetSamples", tex_get_samples},
        {"nvnTextureGetDepthStencilMode", tex_get_dsmode},
        {"nvnTextureGetStride", tex_get_stride},
        {"nvnTextureGetTextureAddress", tex_get_addr},
        {"nvnTextureGetViewOffset", n_zero},
        {"nvnTextureCompare", n_zero},
        {"nvnTextureWriteTexels", n_nop},
        {"nvnTextureWriteTexelsStrided", n_nop},
        {"nvnTextureFlushTexels", n_nop},
        {"nvnTextureReadTexels", n_nop},
        {"nvnTextureReadTexelsStrided", n_nop},
        {"nvnQueueInitialize", queue_init},
        {"nvnQueueSubmitCommands", queue_submit},
        {"nvnQueuePresentTexture", queue_present},
        {"nvnQueueFlush", queue_flush},
        {"nvnQueueFenceSync", n_one},
        {"nvnQueueWaitSync", n_nop},
        {"nvnWindowBuilderSetDefaults", win_builder_defaults},
        {"nvnWindowBuilderSetDevice", n_nop},
        {"nvnWindowBuilderSetTextures", win_builder_textures},
        {"nvnWindowInitialize", win_init},
        {"nvnWindowAcquireTexture", win_acquire},
        {"nvnWindowSetPresentInterval", win_set_interval},
        {"nvnWindowSetCrop", win_set_crop},
        {"nvnProgramInitialize", n_one},
        {"nvnProgramSetShaders", n_one},
        {"nvnSyncInitialize", sync_init},
        {"nvnSyncFinalize", n_nop},
        {"nvnSyncWait", sync_wait},
    };

    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
