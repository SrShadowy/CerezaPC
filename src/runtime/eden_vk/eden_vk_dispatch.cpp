// CerezaPC Eden Vulkan Engine — NVN ABI Dispatcher
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 300 lines.

#include <cstring>

#include "eden_vk_bridge.h"
#include "eden_vk_cmd.h"
#include "eden_vk_conv.hpp"
#include "eden_vk_state.hpp"
#include "guest_mem.h"
#include "../nvn_vk/nvn_vk_state.h"
#include "video_core/textures/texture.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define RET(v) (c->x[0] = (uint64_t)(v))

extern "C" {
int nvn_pool_range(uint64_t pool, uint64_t *mem, uint64_t *size);
void display_present_plan(int vulkan);
void display_present_done(int fight);
void display_pace(void);
void display_set_interval(int n);
void display_clock_sample(uint64_t index_ptr);
int display_wait_refresh(void);
}

namespace Cereza::Eden {

static void *hnew(uint64_t g, uint32_t kind, size_t size) {
    void *p = calloc(1, size);
    wr64(g, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(p)));
    wr32(g + 8, kind);
    return p;
}

static void n_nop(Ctx *c) { (void)c; }
static void n_one(Ctx *c) { RET(1); }
static void n_zero(Ctx *c) { RET(0); }

static void dev_init(Ctx *c) { hnew(A0, K_NVN_DEV, 8); RET(1); }
static void dev_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)((uint32_t)A1 | (uint32_t)A2 << 20) | 0x100000000ull); }
static void dev_texel_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_img_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1); }
static void dev_sep_tex_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_sep_smp_handle(Ctx *c) { RET((uint64_t)(int64_t)((int32_t)(uint32_t)A1 << 20)); }
static void dev_origin_mode(Ctx *c) { CmdSetWindowOriginMode(static_cast<int>(A1)); }
static void dev_depth_mode(Ctx *c) { CmdSetDepthMode(static_cast<int>(A1)); }

static uint64_t ResolvePoolAddr(uint64_t pool_guest, uint64_t offset) {
    uint64_t pool_mem = 0, pool_size = 0;
    if (pool_guest >= 0x1000 && !nvn_pool_range(pool_guest, &pool_mem, &pool_size)) {
        pool_mem = rd64(pool_guest);
    }
    return pool_mem ? (pool_mem + offset) : offset;
}

static void pool_init(Ctx *c) {
    uint64_t mem = rd64(A1), size = rd64(A1 + 8);
    wr64(A0, mem);
    wr64(A0 + 8, size);
    eden_vk_map_memory(mem, size);
    RET(1);
}

static void InitDescPool(Ctx *c, uint32_t kind) {
    BridgePool *bp = static_cast<BridgePool*>(hnew(A0, kind, sizeof(BridgePool)));
    bp->gpu_addr = ResolvePoolAddr(A1, A2);
    bp->count = static_cast<uint32_t>(c->x[3]);
    RET(1);
}
static void tpool_init(Ctx *c) { InitDescPool(c, K_NVN_TPOOL); }
static void spool_init(Ctx *c) { InitDescPool(c, K_NVN_SPOOL); }

static void tpool_register_tex(Ctx *c) {
    auto *bp = static_cast<BridgePool*>(hobj(A0, K_NVN_TPOOL));
    uint32_t id = static_cast<uint32_t>(A1);
    auto *tex = static_cast<BridgeTexture*>(hobj(A2, K_NVN_TEX));
    const NvnVkTexView *view = (c->x[3] >= 0x1000)
        ? reinterpret_cast<const NvnVkTexView*>(static_cast<uintptr_t>(c->x[3])) : nullptr;
    if (bp && tex && bp->gpu_addr >= GUEST_BASE_ADDR && id < bp->count) {
        Tegra::Texture::TICEntry tic;
        FillTicEntry(*tex, view, tic);
        uint64_t dst = bp->gpu_addr + static_cast<uint64_t>(id) * 32u;
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(dst)), &tic, 32);
        eden_vk_notify_cpu_write(dst, 32);
    }
}

static void spool_register_smp(Ctx *c) {
    auto *bp = static_cast<BridgePool*>(hobj(A0, K_NVN_SPOOL));
    uint32_t id = static_cast<uint32_t>(A1);
    const auto *smp = (A2 >= 0x1000)
        ? reinterpret_cast<const NvnVkSamplerParams*>(static_cast<uintptr_t>(A2)) : nullptr;
    if (bp && smp && bp->gpu_addr >= GUEST_BASE_ADDR && id < bp->count) {
        Tegra::Texture::TSCEntry tsc;
        FillTscEntry(*smp, tsc);
        uint64_t dst = bp->gpu_addr + static_cast<uint64_t>(id) * 32u;
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(dst)), &tsc, 32);
        eden_vk_notify_cpu_write(dst, 32);
    }
}

static void tex_init(Ctx *c) {
    auto *t = static_cast<BridgeTexture*>(hnew(A0, K_NVN_TEX, sizeof(BridgeTexture)));
    const auto *b = reinterpret_cast<const NvnVkTexBuilder*>(static_cast<uintptr_t>(A1));
    if (b) {
        ComputeTextureLayout(*t, *b);
        uint64_t base = ResolvePoolAddr(b->pool, 0);
        t->gpu_addr = base ? (base + b->offset) : 0;
        if (b->packaged >= 0x1000 && t->gpu_addr >= GUEST_BASE_ADDR &&
            b->packaged != t->gpu_addr && t->size > 0) {
            std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(t->gpu_addr)),
                        reinterpret_cast<const void*>(static_cast<uintptr_t>(b->packaged)), t->size);
            eden_vk_notify_cpu_write(t->gpu_addr, t->size);
        }
    }
    RET(1);
}

static void tex_get_w(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->width : 0); }
static void tex_get_h(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->height : 0); }
static void tex_get_d(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->depth : 0); }
static void tex_get_lvl(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->levels : 0); }
static void tex_get_fmt(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->format : 0); }
static void tex_get_tgt(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->target : 0); }
static void tex_get_flg(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->flags : 0); }
static void tex_get_smp(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->samples : 0); }
static void tex_get_dsm(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->dsmode : 0); }
static void tex_get_str(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->stride : 0); }
static void tex_get_addr(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->gpu_addr : 0); }
static void tex_get_pool(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->pool_guest : 0); }
static void tex_get_off(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->offset : 0); }
static void tex_get_sz(Ctx *c) { auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX)); RET(t ? t->size : 0); }
static void tex_get_swz(Ctx *c) {
    auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX));
    for (int i = 0; i < 4; ++i) if (c->x[1 + i]) wr32(c->x[1 + i], t ? t->swz[i] : 0);
}
static void tex_write_impl(Ctx *c, int64_t row_stride, int64_t img_stride) {
    auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX));
    const auto *view = (A1 >= 0x1000) ? reinterpret_cast<const NvnVkTexView*>(static_cast<uintptr_t>(A1)) : nullptr;
    const auto *region = (A2 >= 0x1000) ? reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(A2)) : nullptr;
    const void *data = (c->x[3] >= 0x1000) ? reinterpret_cast<const void*>(static_cast<uintptr_t>(c->x[3])) : nullptr;
    if (t && region && data) WriteTextureTexels(*t, view, region, data, row_stride, img_stride);
}
static void tex_write_texels(Ctx *c) { tex_write_impl(c, 0, 0); }
static void tex_write_texels_strided(Ctx *c) { tex_write_impl(c, static_cast<int64_t>(c->x[4]), static_cast<int64_t>(c->x[5])); }
static void tex_flush_texels(Ctx *c) {
    auto *t = static_cast<BridgeTexture*>(hobj(A0, K_NVN_TEX));
    if (t && t->gpu_addr && t->size) eden_vk_notify_cpu_write(t->gpu_addr, t->size);
}

static void queue_init(Ctx *c) { hnew(A0, K_NVN_QUEUE, 8); RET(1); }
static void queue_submit(Ctx *c) {
    int count = static_cast<int>(A1);
    for (int i = 0; i < count; i++) {
        auto *cmd = static_cast<EdenCmdBuf*>(hobj(rd64(A2 + static_cast<uint64_t>(i) * 8), K_NVN_CMD));
        if (cmd) CmdSubmit(cmd);
    }
}

static void queue_present(Ctx *c) {
    auto *w = static_cast<BridgeWindow*>(hobj(A1, K_NVN_WIN));
    display_present_plan(1);
    if (w && w->count > 0 && static_cast<int>(A2) >= 0 && static_cast<int>(A2) < w->count) {
        const BridgeTexture& tex = w->textures[static_cast<int>(A2)];
        eden_vk_present_texture(tex.gpu_addr, tex.width, tex.height, tex.format);
    }
    display_pace();
    display_present_done(0);
}

static void queue_flush(Ctx *c) {
    (void)c;
    auto& state = GetBridgeState();
    if (state.initialized && state.gpu) state.gpu->WaitForIdle();
}

static void win_builder_defaults(Ctx *c) { std::memset(reinterpret_cast<void*>(A0), 0, 0x40); }
static void win_builder_textures(Ctx *c) {
    int n = static_cast<int>(A1) < 8 ? static_cast<int>(A1) : 8;
    wr8(A0, static_cast<uint8_t>(n));
    for (int i = 0; i < n; i++) wr64(A0 + 8 + static_cast<uint64_t>(i) * 8, rd64(A2 + static_cast<uint64_t>(i) * 8));
}

static void win_init(Ctx *c) {
    auto *w = static_cast<BridgeWindow*>(hnew(A0, K_NVN_WIN, sizeof(BridgeWindow)));
    w->count = static_cast<int>(rd32(A1) & 0xff) <= 8 ? static_cast<int>(rd32(A1) & 0xff) : 0;
    w->interval = rd8(A1 + 4);
    display_set_interval(w->interval);
    for (int i = 0; i < w->count; i++) {
        auto *tex = static_cast<BridgeTexture*>(hobj(rd64(A1 + 8 + static_cast<uint64_t>(i) * 8), K_NVN_TEX));
        if (tex) w->textures[i] = *tex;
    }
    RET(1);
}

static uint64_t g_window_sync = 0;
static void win_acquire(Ctx *c) {
    auto *w = static_cast<BridgeWindow*>(hobj(A0, K_NVN_WIN));
    if (w && c->x[2]) {
        int idx = w->active_idx;
        w->active_idx = (w->active_idx + 1) % (w->count ? w->count : 1);
        wr32(c->x[2], static_cast<uint32_t>(idx));
    }
    g_window_sync = A1;
    display_clock_sample(c->x[2]);
    RET(0);
}
static void win_set_interval(Ctx *c) { display_set_interval(static_cast<int>(A1)); }
static void win_get_interval(Ctx *c) { auto *w = static_cast<BridgeWindow*>(hobj(A0, K_NVN_WIN)); RET(w ? w->interval : 1); }
static void win_get_num_tex(Ctx *c) { auto *w = static_cast<BridgeWindow*>(hobj(A0, K_NVN_WIN)); RET(w ? w->count : 1); }
static void win_set_crop(Ctx *c) {
    auto *w = static_cast<BridgeWindow*>(hobj(A0, K_NVN_WIN));
    if (!w) return;
    w->crop_x = static_cast<int>(A1);
    w->crop_y = static_cast<int>(A2);
    w->crop_w = static_cast<int>(c->x[3]);
    w->crop_h = static_cast<int>(c->x[4]);
}
static void win_get_crop(Ctx *c) {
    auto *w = static_cast<BridgeWindow*>(hobj(A0, K_NVN_WIN));
    if (!w || A1 < 0x1000) return;
    wr32(A1, static_cast<uint32_t>(w->crop_x));
    wr32(A1 + 4, static_cast<uint32_t>(w->crop_y));
    wr32(A1 + 8, static_cast<uint32_t>(w->crop_w));
    wr32(A1 + 12, static_cast<uint32_t>(w->crop_h));
}

static void sync_init(Ctx *c) { hnew(A0, K_NVN_SYNC, 8); RET(1); }
static void sync_wait(Ctx *c) { if (A0 && A0 == g_window_sync) display_wait_refresh(); RET(0); }

static void prog_init(Ctx *c) { hnew(A0, K_NVN_PROG, sizeof(BridgeProgram)); RET(1); }
static void prog_set_shaders_impl(Ctx *c, uint64_t stride) {
    auto *p = static_cast<BridgeProgram*>(hobj(A0, K_NVN_PROG));
    if (!p) p = static_cast<BridgeProgram*>(hnew(A0, K_NVN_PROG, sizeof(BridgeProgram)));
    int count = static_cast<int>(A1);
    if (p && A2 >= 0x1000) {
        for (int i = 0; i < count && i < 6; i++) {
            uint64_t data = rd64(A2 + static_cast<uint64_t>(i) * stride);
            uint64_t control = rd64(A2 + static_cast<uint64_t>(i) * stride + 8);
            if (!control || rd32(control) != 0x98761234u) continue;
            uint32_t nvn_stage = rd32(control + 0x714);
            if (nvn_stage >= 6) continue;
            uint32_t code_size = rd32(control + 0x6f8), c_size = rd32(control + 0x6fc), c_off = rd32(control + 0x700);
            uint64_t sph_addr = 0;
            if (nvn_stage == 5) {
                uint32_t off = rd32(control + 0x708);
                if (off >= (1u << 20)) off = 0;
                sph_addr = data ? (data + off) : 0;
                p->stages[5].block_dim_x = std::max(1u, rd32(control + 0x748));
                p->stages[5].block_dim_y = std::max(1u, rd32(control + 0x74c));
                p->stages[5].block_dim_z = std::max(1u, rd32(control + 0x750));
                p->stages[5].shared_alloc = rd32(control + 0x754);
                p->stages[5].local_pos_alloc = rd32(control + 0x758);
            } else {
                sph_addr = (data && rd32(data) == 0x12345678u) ? (data + 0x30) : data;
            }
            p->stages[nvn_stage].code_addr = sph_addr;
            p->stages[nvn_stage].code_size = code_size;
            p->stages[nvn_stage].cdata_addr = (data && c_size && c_off < (4u << 20)) ? (data + c_off) : 0;
            p->stages[nvn_stage].cdata_size = (c_size < (1u << 20)) ? c_size : 0;
            p->stages[nvn_stage].nvn_stage = nvn_stage;
            p->stages[nvn_stage].valid = (sph_addr != 0);
        }
    }
    RET(1);
}
static void prog_set_shaders(Ctx *c) { prog_set_shaders_impl(c, 16); }
static void prog_set_shaders_ext(Ctx *c) { prog_set_shaders_impl(c, 24); }

} // namespace Cereza::Eden

using namespace Cereza::Eden;

extern "C" ImportFn eden_vk_pick(const char *name) {
    ImportFn cfn = EdenPickCmd(name);
    if (cfn) return cfn;
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnDeviceInitialize", dev_init}, {"nvnDeviceGetTextureHandle", dev_tex_handle},
        {"nvnDeviceGetTexelFetchHandle", dev_texel_handle}, {"nvnDeviceGetImageHandle", dev_img_handle},
        {"nvnDeviceGetSeparateTextureHandle", dev_sep_tex_handle}, {"nvnDeviceGetSeparateSamplerHandle", dev_sep_smp_handle},
        {"nvnDeviceSetWindowOriginMode", dev_origin_mode}, {"nvnDeviceSetDepthMode", dev_depth_mode},
        {"nvnDeviceRegisterFastClearColor", n_nop}, {"nvnDeviceRegisterFastClearDepth", n_nop},
        {"nvnMemoryPoolInitialize", pool_init}, {"nvnTextureInitialize", tex_init},
        {"nvnTextureFinalize", n_nop}, {"nvnTextureGetFlags", tex_get_flg},
        {"nvnTextureGetTarget", tex_get_tgt}, {"nvnTextureGetWidth", tex_get_w},
        {"nvnTextureGetHeight", tex_get_h}, {"nvnTextureGetDepth", tex_get_d},
        {"nvnTextureGetLevels", tex_get_lvl}, {"nvnTextureGetFormat", tex_get_fmt},
        {"nvnTextureGetSamples", tex_get_smp}, {"nvnTextureGetSwizzle", tex_get_swz},
        {"nvnTextureGetDepthStencilMode", tex_get_dsm}, {"nvnTextureGetStride", tex_get_str},
        {"nvnTextureGetTextureAddress", tex_get_addr}, {"nvnTextureGetMemoryPool", tex_get_pool},
        {"nvnTextureGetMemoryOffset", tex_get_off}, {"nvnTextureGetStorageSize", tex_get_sz},
        {"nvnTextureGetViewOffset", n_zero}, {"nvnTextureGetZCullStorageSize", n_zero},
        {"nvnTextureWriteTexels", tex_write_texels}, {"nvnTextureWriteTexelsStrided", tex_write_texels_strided},
        {"nvnTextureFlushTexels", tex_flush_texels},
        {"nvnTexturePoolInitialize", tpool_init}, {"nvnTexturePoolSetDebugLabel", n_nop},
        {"nvnTexturePoolRegisterTexture", tpool_register_tex}, {"nvnTexturePoolRegisterImage", tpool_register_tex},
        {"nvnSamplerPoolInitialize", spool_init}, {"nvnSamplerPoolSetDebugLabel", n_nop},
        {"nvnSamplerPoolRegisterSampler", spool_register_smp}, {"nvnSamplerPoolRegisterSamplerBuilder", spool_register_smp},
        {"nvnQueueInitialize", queue_init}, {"nvnQueueSubmitCommands", queue_submit},
        {"nvnQueuePresentTexture", queue_present}, {"nvnQueueFlush", queue_flush},
        {"nvnQueueFinish", queue_flush}, {"nvnQueueFenceSync", n_one}, {"nvnQueueWaitSync", n_nop},
        {"nvnWindowBuilderSetDefaults", win_builder_defaults}, {"nvnWindowBuilderSetDevice", n_nop},
        {"nvnWindowBuilderSetTextures", win_builder_textures}, {"nvnWindowInitialize", win_init},
        {"nvnWindowFinalize", n_nop}, {"nvnWindowAcquireTexture", win_acquire},
        {"nvnWindowSetPresentInterval", win_set_interval}, {"nvnWindowGetPresentInterval", win_get_interval},
        {"nvnWindowGetNumTextures", win_get_num_tex}, {"nvnWindowGetNumActiveTextures", win_get_num_tex},
        {"nvnWindowSetCrop", win_set_crop}, {"nvnWindowGetCrop", win_get_crop},
        {"nvnProgramInitialize", prog_init}, {"nvnProgramSetShaders", prog_set_shaders},
        {"nvnProgramSetShadersExt", prog_set_shaders_ext}, {"nvnSyncInitialize", sync_init},
        {"nvnSyncFinalize", n_nop}, {"nvnSyncWait", sync_wait},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    ImportFn sfn = nvn_vk_pick_state(name);
    if (sfn) return sfn;
    return nvn_vk_pick_builder(name);
}
