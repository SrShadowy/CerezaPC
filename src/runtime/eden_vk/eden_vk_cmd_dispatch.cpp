// CerezaPC Eden Vulkan Engine — Command Buffer NVN Dispatcher
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 300 lines.

#include <algorithm>
#include <cstring>

#include "eden_vk_cmd.h"
#include "eden_vk_state.hpp"
#include "guest_mem.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(a) (reinterpret_cast<const void*>(static_cast<uintptr_t>(a)))

namespace Cereza::Eden {

static void c_nop(Ctx *c) { (void)c; }
static void c_one(Ctx *c) { RET(1); }

static void cmd_init(Ctx *c) { CmdGet(A0); RET(1); }
static void cmd_begin(Ctx *c) { CmdBegin(CmdGet(A0)); }
static void cmd_end(Ctx *c) { CmdEnd(CmdGet(A0)); RET(A0); }
static void cmd_is_rec(Ctx *c) { EdenCmdBuf *cmd = CmdGet(A0); RET(cmd ? cmd->recording : 0); }

static void cmd_call(Ctx *c) {
    if (A2 >= 0x1000 && A1 > 0) CmdCallCommands(CmdGet(A0), static_cast<int>(A1), static_cast<const uint64_t*>(P(A2)));
}
static void cmd_copy_cmds(Ctx *c) {
    if (A2 >= 0x1000 && A1 > 0) CmdCopyCommands(CmdGet(A0), static_cast<int>(A1), static_cast<const uint64_t*>(P(A2)));
}

static void cmd_set_rts(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int count = static_cast<int>(A1);
    uint64_t rts_ptr = A2, cvs_ptr = A3, depth = c->x[4], dview_ptr = c->x[5];
    uint64_t rts[8] = {0};
    NvnVkTexView cviews[8]{};
    uint8_t has_cv[8] = {0};
    if (rts_ptr >= 0x1000 && count > 0) {
        int n = std::min(count, 8);
        for (int i = 0; i < n; i++) {
            rts[i] = rd64(rts_ptr + static_cast<uint64_t>(i) * 8);
            if (cvs_ptr >= 0x1000) {
                uint64_t vp = rd64(cvs_ptr + static_cast<uint64_t>(i) * 8);
                if (vp >= 0x1000) {
                    cviews[i] = *reinterpret_cast<const NvnVkTexView*>(P(vp));
                    has_cv[i] = 1;
                }
            }
        }
    }
    const NvnVkTexView* dview = (dview_ptr >= 0x1000)
        ? reinterpret_cast<const NvnVkTexView*>(P(dview_ptr)) : nullptr;
    CmdSetRenderTargets(cmd, count, rts, cviews, has_cv, depth, dview);
}

static void cmd_clear_col(Ctx *c) {
    if (A2 >= 0x1000) {
        const float *col = static_cast<const float*>(P(A2));
        CmdClearColor(CmdGet(A0), static_cast<int>(A1), col[0], col[1], col[2], col[3]);
    }
}

static void cmd_clear_ds(Ctx *c) {
    CmdClearDepthStencil(CmdGet(A0), c->v[0].f[0], static_cast<int>(A1),
                         static_cast<uint32_t>(A2), static_cast<uint32_t>(A3));
}

static void cmd_viewport(Ctx *c) {
    CmdSetViewportIdx(CmdGet(A0), 0, static_cast<float>(static_cast<int32_t>(A1)),
                      static_cast<float>(static_cast<int32_t>(A2)),
                      static_cast<float>(static_cast<int32_t>(A3)),
                      static_cast<float>(static_cast<int32_t>(c->x[4])));
}

static void cmd_viewports(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int first = static_cast<int>(A1), count = static_cast<int>(A2);
    if (A3 >= 0x1000 && count > 0) {
        const float *vp = static_cast<const float*>(P(A3));
        for (int i = 0; i < count; ++i) {
            CmdSetViewportIdx(cmd, first + i, vp[i * 4], vp[i * 4 + 1], vp[i * 4 + 2], vp[i * 4 + 3]);
        }
    }
}

static void cmd_scissor(Ctx *c) {
    CmdSetScissorIdx(CmdGet(A0), 0, static_cast<int32_t>(A1), static_cast<int32_t>(A2),
                     static_cast<int32_t>(A3), static_cast<int32_t>(c->x[4]));
}

static void cmd_scissors(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int first = static_cast<int>(A1), count = static_cast<int>(A2);
    if (A3 >= 0x1000 && count > 0) {
        const int32_t *sc = static_cast<const int32_t*>(P(A3));
        for (int i = 0; i < count; ++i) {
            CmdSetScissorIdx(cmd, first + i, sc[i * 4], sc[i * 4 + 1], sc[i * 4 + 2], sc[i * 4 + 3]);
        }
    }
}

static void cmd_depth_range(Ctx *c) {
    CmdSetDepthRangeIdx(CmdGet(A0), 0, c->v[0].f[0], c->v[1].f[0]);
}

static void cmd_depth_ranges(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int first = static_cast<int>(A1), count = static_cast<int>(A2);
    if (A3 >= 0x1000 && count > 0) {
        const float *r = static_cast<const float*>(P(A3));
        for (int i = 0; i < count; ++i) CmdSetDepthRangeIdx(cmd, first + i, r[i * 2], r[i * 2 + 1]);
    }
}

static void cmd_set_tpool(Ctx *c) {
    BridgePool *bp = static_cast<BridgePool*>(hobj(A1, K_NVN_TPOOL));
    if (bp) CmdSetTexturePool(CmdGet(A0), bp->gpu_addr, bp->count > 0 ? bp->count - 1 : 0);
}

static void cmd_set_spool(Ctx *c) {
    BridgePool *bp = static_cast<BridgePool*>(hobj(A1, K_NVN_SPOOL));
    if (bp) CmdSetSamplerPool(CmdGet(A0), bp->gpu_addr, bp->count > 0 ? bp->count - 1 : 0);
}

static void cmd_bind_prog(Ctx *c) { CmdBindProgram(CmdGet(A0), A1, static_cast<uint32_t>(A2)); }
static void cmd_bind_vb(Ctx *c) { CmdBindVertexBuffer(CmdGet(A0), static_cast<int>(A1), A2, A3, 0); }

static void cmd_bind_vbs(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int first = static_cast<int>(A1), count = static_cast<int>(A2);
    if (A3 >= 0x1000 && count > 0) {
        for (int i = 0; i < count && (first + i) < 32; ++i) {
            CmdBindVertexBuffer(cmd, first + i, rd64(A3 + i * 16u), rd64(A3 + i * 16u + 8), 0);
        }
    }
}

static void cmd_bind_vattrs(Ctx *c) {
    if (A2 >= 0x1000 && A1 > 0) CmdBindVertexAttribState(CmdGet(A0), static_cast<int>(A1), static_cast<const uint32_t*>(P(A2)));
}
static void cmd_bind_vstreams(Ctx *c) {
    if (A2 >= 0x1000 && A1 > 0) CmdBindVertexStreamState(CmdGet(A0), static_cast<int>(A1), static_cast<const uint64_t*>(P(A2)));
}

static void cmd_bind_ub(Ctx *c) {
    CmdBindUniformBuffer(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, c->x[4]);
}

static void cmd_bind_ubs(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int stage = static_cast<int>(A1), first = static_cast<int>(A2), count = static_cast<int>(A3);
    if (c->x[4] >= 0x1000 && count > 0) {
        for (int i = 0; i < count; ++i) {
            CmdBindUniformBuffer(cmd, stage, first + i, rd64(c->x[4] + i * 16u), rd64(c->x[4] + i * 16u + 8));
        }
    }
}

static void cmd_bind_ubs_def(Ctx *c) {
    CmdBindUniformBuffersDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4]);
}

static void cmd_bind_sb(Ctx *c) {
    CmdBindStorageBuffer(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, c->x[4]);
}

static void cmd_bind_sbs(Ctx *c) {
    EdenCmdBuf *cmd = CmdGet(A0);
    int stage = static_cast<int>(A1), first = static_cast<int>(A2), count = static_cast<int>(A3);
    if (c->x[4] >= 0x1000 && count > 0) {
        for (int i = 0; i < count; ++i) {
            CmdBindStorageBuffer(cmd, stage, first + i, rd64(c->x[4] + i * 16u), rd64(c->x[4] + i * 16u + 8));
        }
    }
}

static void cmd_bind_sbs_def(Ctx *c) {
    CmdBindStorageBuffersDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4]);
}

static void cmd_bind_tex(Ctx *c) { CmdBindTexture(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, 0); }
static void cmd_bind_sep_tex(Ctx *c) { CmdBindTexture(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, 1); }
static void cmd_bind_sep_smp(Ctx *c) { CmdBindTexture(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, 2); }
static void cmd_bind_texs(Ctx *c) {
    if (c->x[4] >= 0x1000 && A3 > 0) CmdBindTextures(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), static_cast<const uint64_t*>(P(c->x[4])), 0);
}
static void cmd_bind_sep_texs(Ctx *c) {
    if (c->x[4] >= 0x1000 && A3 > 0) CmdBindTextures(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), static_cast<const uint64_t*>(P(c->x[4])), 1);
}
static void cmd_bind_sep_smps(Ctx *c) {
    if (c->x[4] >= 0x1000 && A3 > 0) CmdBindTextures(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), static_cast<const uint64_t*>(P(c->x[4])), 2);
}
static void cmd_bind_texs_def(Ctx *c) {
    CmdBindTexturesDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4], 0);
}
static void cmd_bind_sep_texs_def(Ctx *c) {
    CmdBindTexturesDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4], 1);
}
static void cmd_bind_sep_smps_def(Ctx *c) {
    CmdBindTexturesDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4], 2);
}
static void cmd_bind_img(Ctx *c) { CmdBindTexture(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), A3, 3); }
static void cmd_bind_imgs(Ctx *c) {
    if (c->x[4] >= 0x1000 && A3 > 0) CmdBindTextures(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), static_cast<const uint64_t*>(P(c->x[4])), 3);
}
static void cmd_bind_imgs_def(Ctx *c) {
    CmdBindTexturesDeferred(CmdGet(A0), static_cast<int>(A1), static_cast<int>(A2), static_cast<int>(A3), c->x[4], 3);
}
static void cmd_dispatch_compute(Ctx *c) {
    CmdDispatchCompute(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2), static_cast<uint32_t>(A3));
}

static void cmd_draw_arrays(Ctx *c) { CmdDrawArrays(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2), static_cast<uint32_t>(A3), 0, 1); }
static void cmd_draw_arrays_inst(Ctx *c) {
    CmdDrawArrays(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2),
                  static_cast<uint32_t>(A3), static_cast<uint32_t>(c->x[4]), static_cast<uint32_t>(c->x[5]));
}
static void cmd_draw_elements(Ctx *c) {
    CmdDrawElements(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2),
                    static_cast<uint32_t>(A3), c->x[4], 0, 0, 1);
}
static void cmd_draw_elements_bv(Ctx *c) {
    CmdDrawElements(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2),
                    static_cast<uint32_t>(A3), c->x[4], static_cast<int32_t>(c->x[5]), 0, 1);
}
static void cmd_draw_elements_inst(Ctx *c) {
    CmdDrawElements(CmdGet(A0), static_cast<uint32_t>(A1), static_cast<uint32_t>(A2),
                    static_cast<uint32_t>(A3), c->x[4], static_cast<int32_t>(c->x[5]),
                    static_cast<uint32_t>(c->x[6]), static_cast<uint32_t>(c->x[7]));
}

static void cmd_update_ubo(Ctx *c) {
    if (c->x[5] >= 0x1000 && c->x[4] > 0) CmdUpdateUniformBuffer(CmdGet(A0), A1 + A3, c->x[4], P(c->x[5]));
}
static void cmd_clear_buf(Ctx *c) { CmdClearBuffer(CmdGet(A0), A1, A2, static_cast<uint32_t>(A3)); }
static void cmd_copy_buf(Ctx *c) { CmdCopyBufferToBuffer(CmdGet(A0), A1, A2, A3); }

static void cmd_blend(Ctx *c) { if (A1 >= 0x1000) CmdBindBlendState(CmdGet(A0), static_cast<const uint8_t*>(P(A1))); }
static void cmd_color(Ctx *c) { if (A1 >= 0x1000) CmdBindColorState(CmdGet(A0), static_cast<const uint8_t*>(P(A1))); }
static void cmd_chanmask(Ctx *c) { if (A1 >= 0x1000) CmdBindChannelMaskState(CmdGet(A0), rd32(A1)); }
static void cmd_poly(Ctx *c) { if (A1 >= 0x1000) CmdBindPolygonState(CmdGet(A0), static_cast<const uint8_t*>(P(A1))); }
static void cmd_ds(Ctx *c) { if (A1 >= 0x1000) CmdBindDepthStencilState(CmdGet(A0), rd64(A1)); }
static void cmd_ms(Ctx *c) { if (A1 >= 0x1000) CmdBindMultisampleState(CmdGet(A0), static_cast<const uint8_t*>(P(A1))); }
static void cmd_blend_col(Ctx *c) { if (A1 >= 0x1000) CmdSetBlendColor(CmdGet(A0), static_cast<const float*>(P(A1))); }
static void cmd_alpha_ref(Ctx *c) { CmdSetAlphaRef(CmdGet(A0), c->v[0].f[0]); }
static void cmd_stencil_ref(Ctx *c) { CmdSetStencilRef(CmdGet(A0), static_cast<int>(A1), static_cast<uint32_t>(A2)); }
static void cmd_stencil_mask(Ctx *c) { CmdSetStencilMask(CmdGet(A0), static_cast<int>(A1), static_cast<uint32_t>(A2)); }
static void cmd_stencil_vmask(Ctx *c) { CmdSetStencilValueMask(CmdGet(A0), static_cast<int>(A1), static_cast<uint32_t>(A2)); }
static void cmd_line_w(Ctx *c) { CmdSetLineWidth(CmdGet(A0), c->v[0].f[0]); }
static void cmd_depth_clamp(Ctx *c) { CmdSetDepthClamp(CmdGet(A0), (A1 & 1) != 0); }
static void cmd_poly_off(Ctx *c) { CmdSetPolygonOffsetClamp(CmdGet(A0), c->v[0].f[0], c->v[1].f[0], c->v[2].f[0]); }
static void cmd_prim_rest(Ctx *c) { CmdSetPrimitiveRestart(CmdGet(A0), (A1 & 1) != 0, static_cast<uint32_t>(A2)); }
static void cmd_depth_bounds(Ctx *c) { CmdSetDepthBounds(CmdGet(A0), (A1 & 1) != 0, c->v[0].f[0], c->v[1].f[0]); }

ImportFn EdenPickCmd(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnCommandBufferInitialize", cmd_init}, {"nvnCommandBufferBeginRecording", cmd_begin},
        {"nvnCommandBufferEndRecording", cmd_end}, {"nvnCommandBufferIsRecording", cmd_is_rec},
        {"nvnCommandBufferCallCommands", cmd_call}, {"nvnCommandBufferCopyCommands", cmd_copy_cmds},
        {"nvnCommandBufferSetRenderTargets", cmd_set_rts}, {"nvnCommandBufferClearColor", cmd_clear_col},
        {"nvnCommandBufferClearColori", cmd_clear_col}, {"nvnCommandBufferClearColorui", cmd_clear_col},
        {"nvnCommandBufferClearDepthStencil", cmd_clear_ds}, {"nvnCommandBufferClearTexture", c_nop},
        {"nvnCommandBufferClearTexturei", c_nop}, {"nvnCommandBufferClearTextureui", c_nop},
        {"nvnCommandBufferSetViewport", cmd_viewport}, {"nvnCommandBufferSetViewports", cmd_viewports},
        {"nvnCommandBufferSetScissor", cmd_scissor}, {"nvnCommandBufferSetScissors", cmd_scissors},
        {"nvnCommandBufferSetDepthRange", cmd_depth_range}, {"nvnCommandBufferSetDepthRanges", cmd_depth_ranges},
        {"nvnCommandBufferSetTexturePool", cmd_set_tpool}, {"nvnCommandBufferSetSamplerPool", cmd_set_spool},
        {"nvnCommandBufferBindProgram", cmd_bind_prog}, {"nvnCommandBufferBindVertexBuffer", cmd_bind_vb},
        {"nvnCommandBufferBindVertexBuffers", cmd_bind_vbs}, {"nvnCommandBufferBindUniformBuffer", cmd_bind_ub},
        {"nvnCommandBufferBindUniformBuffers", cmd_bind_ubs}, {"nvnCommandBufferBindUniformBuffersDeferred", cmd_bind_ubs_def},
        {"nvnCommandBufferBindTexture", cmd_bind_tex}, {"nvnCommandBufferBindTextures", cmd_bind_texs},
        {"nvnCommandBufferBindTexturesDeferred", cmd_bind_texs_def}, {"nvnCommandBufferBindSeparateTexture", cmd_bind_sep_tex},
        {"nvnCommandBufferBindSeparateTextures", cmd_bind_sep_texs}, {"nvnCommandBufferBindSeparateTexturesDeferred", cmd_bind_sep_texs_def},
        {"nvnCommandBufferBindSeparateSampler", cmd_bind_sep_smp}, {"nvnCommandBufferBindSeparateSamplers", cmd_bind_sep_smps},
        {"nvnCommandBufferBindSeparateSamplersDeferred", cmd_bind_sep_smps_def}, {"nvnCommandBufferBindImage", cmd_bind_img},
        {"nvnCommandBufferBindImages", cmd_bind_imgs}, {"nvnCommandBufferBindImagesDeferred", cmd_bind_imgs_def},
        {"nvnCommandBufferBindStorageBuffer", cmd_bind_sb}, {"nvnCommandBufferBindStorageBuffers", cmd_bind_sbs},
        {"nvnCommandBufferBindStorageBuffersDeferred", cmd_bind_sbs_def}, {"nvnCommandBufferBindBlendState", cmd_blend},
        {"nvnCommandBufferBindChannelMaskState", cmd_chanmask}, {"nvnCommandBufferBindColorState", cmd_color},
        {"nvnCommandBufferBindDepthStencilState", cmd_ds}, {"nvnCommandBufferBindMultisampleState", cmd_ms},
        {"nvnCommandBufferBindPolygonState", cmd_poly}, {"nvnCommandBufferBindVertexAttribState", cmd_bind_vattrs},
        {"nvnCommandBufferBindVertexStreamState", cmd_bind_vstreams}, {"nvnCommandBufferSetBlendColor", cmd_blend_col},
        {"nvnCommandBufferSetAlphaRef", cmd_alpha_ref}, {"nvnCommandBufferSetStencilRef", cmd_stencil_ref},
        {"nvnCommandBufferSetStencilMask", cmd_stencil_mask}, {"nvnCommandBufferSetStencilValueMask", cmd_stencil_vmask},
        {"nvnCommandBufferSetLineWidth", cmd_line_w}, {"nvnCommandBufferSetDepthClamp", cmd_depth_clamp},
        {"nvnCommandBufferSetPolygonOffsetClamp", cmd_poly_off}, {"nvnCommandBufferSetPrimitiveRestart", cmd_prim_rest},
        {"nvnCommandBufferSetDepthBounds", cmd_depth_bounds},
        {"nvnCommandBufferDrawArrays", cmd_draw_arrays}, {"nvnCommandBufferDrawElements", cmd_draw_elements},
        {"nvnCommandBufferDrawArraysInstanced", cmd_draw_arrays_inst},
        {"nvnCommandBufferDrawElementsBaseVertex", cmd_draw_elements_bv},
        {"nvnCommandBufferDrawElementsInstanced", cmd_draw_elements_inst},
        {"nvnCommandBufferBarrier", c_nop}, {"nvnCommandBufferFenceSync", c_one}, {"nvnCommandBufferWaitSync", c_nop},
        {"nvnCommandBufferSetCopyRowStride", c_nop}, {"nvnCommandBufferSetCopyImageStride", c_nop},
        {"nvnCommandBufferCopyBufferToTexture", c_nop}, {"nvnCommandBufferCopyTextureToTexture", c_nop},
        {"nvnCommandBufferCopyTextureToBuffer", c_nop}, {"nvnCommandBufferCopyBufferToBuffer", cmd_copy_buf},
        {"nvnCommandBufferUpdateUniformBuffer", cmd_update_ubo}, {"nvnCommandBufferClearBuffer", cmd_clear_buf},
        {"nvnCommandBufferDispatchCompute", cmd_dispatch_compute},
        {"nvnCommandBufferSetShaderScratchMemory", c_nop},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return nullptr;
}

} // namespace Cereza::Eden
