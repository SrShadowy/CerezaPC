/*
 * CerezaPC NVN Vulkan 1.3 Backend — Command Buffer ABI Dispatcher
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_ctx.h"
#include "cereza_log.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))

static void c_nop(Ctx *c) { (void)c; }
static void c_one(Ctx *c) { RET(1); }
static void c_zero(Ctx *c) { RET(0); }

static void *hobj(uint64_t g, uint32_t kind) {
    return (g >= 0x1000 && rd32(g + 8) == kind) ? (void *)(uintptr_t)rd64(g) : NULL;
}

/* Lifecycle & Execution */
static void cmd_init(Ctx *c) {
    void *p = calloc(1, sizeof(NvnVkCmdBuf));
    wr64(A0, (uint64_t)(uintptr_t)p);
    wr32(A0 + 8, K_NVN_CMD);
    RET(1);
}
static void cmd_begin(Ctx *c) { NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD); if (cmd) nvn_vk_cmd_begin(cmd); }
static void cmd_end(Ctx *c) { NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD); if (cmd) nvn_vk_cmd_end(cmd); RET(A0); }
static void cmd_is_rec(Ctx *c) { NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD); RET(cmd ? cmd->recording : 0); }

/* Render Targets & Clear */
static void cmd_set_rts(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && A1 > 0 && A2) {
        uint64_t tex_ptr = rd64(A2);
        NvnVkTexture *tex = hobj(tex_ptr, K_NVN_TEX);
        if (tex) nvn_vk_cmd_set_render_targets(cmd, tex);
    }
}
static void cmd_clear_col(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && A2) {
        float *col = (float *)(uintptr_t)A2;
        nvn_vk_cmd_clear_color(cmd, col[0], col[1], col[2], col[3]);
    }
}

/* Viewport, Scissor & Draw */
static void cmd_viewport(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && cmd->recording && cmd->cmd && A1) {
        float *vp = (float *)(uintptr_t)A1;
        VkViewport v = { .x = vp[0], .y = vp[1], .width = vp[2], .height = vp[3], .minDepth = 0.0f, .maxDepth = 1.0f };
        vkCmdSetViewport(cmd->cmd, 0, 1, &v);
    }
}
static void cmd_scissor(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && cmd->recording && cmd->cmd && A1) {
        int32_t *sc = (int32_t *)(uintptr_t)A1;
        VkRect2D r = { .offset = { sc[0], sc[1] }, .extent = { (uint32_t)sc[2], (uint32_t)sc[3] } };
        vkCmdSetScissor(cmd->cmd, 0, 1, &r);
    }
}
static void cmd_draw_arrays(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && cmd->recording && cmd->cmd) vkCmdDraw(cmd->cmd, (uint32_t)A2, 1, (uint32_t)A1, 0);
}
static void cmd_draw_elements(Ctx *c) {
    NvnVkCmdBuf *cmd = hobj(A0, K_NVN_CMD);
    if (cmd && cmd->recording && cmd->cmd) vkCmdDrawIndexed(cmd->cmd, (uint32_t)A1, 1, 0, 0, 0);
}

ImportFn nvn_vk_pick_cmd(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnCommandBufferInitialize", cmd_init},
        {"nvnCommandBufferBeginRecording", cmd_begin},
        {"nvnCommandBufferEndRecording", cmd_end},
        {"nvnCommandBufferIsRecording", cmd_is_rec},
        {"nvnCommandBufferSetRenderTargets", cmd_set_rts},
        {"nvnCommandBufferClearColor", cmd_clear_col},
        {"nvnCommandBufferClearColori", cmd_clear_col},
        {"nvnCommandBufferClearColorui", cmd_clear_col},
        {"nvnCommandBufferClearDepthStencil", c_nop},
        {"nvnCommandBufferClearTexture", c_nop},
        {"nvnCommandBufferClearTexturei", c_nop},
        {"nvnCommandBufferClearTextureui", c_nop},
        {"nvnCommandBufferSetViewport", cmd_viewport},
        {"nvnCommandBufferSetViewports", cmd_viewport},
        {"nvnCommandBufferSetScissor", cmd_scissor},
        {"nvnCommandBufferSetScissors", cmd_scissor},
        {"nvnCommandBufferSetTexturePool", c_nop},
        {"nvnCommandBufferSetSamplerPool", c_nop},
        {"nvnCommandBufferSetDepthRange", c_nop},
        {"nvnCommandBufferSetDepthRanges", c_nop},
        {"nvnCommandBufferSetStencilRef", c_nop},
        {"nvnCommandBufferSetStencilValueMask", c_nop},
        {"nvnCommandBufferSetStencilMask", c_nop},
        {"nvnCommandBufferSetPointSize", c_nop},
        {"nvnCommandBufferSetLineWidth", c_nop},
        {"nvnCommandBufferSetPolygonOffsetClamp", c_nop},
        {"nvnCommandBufferSetRasterizerDiscard", c_nop},
        {"nvnCommandBufferSetDepthClamp", c_nop},
        {"nvnCommandBufferSetPrimitiveRestart", c_nop},
        {"nvnCommandBufferSetPatchSize", c_nop},
        {"nvnCommandBufferSetSampleMask", c_nop},
        {"nvnCommandBufferSetCopyRowStride", c_nop},
        {"nvnCommandBufferSetCopyImageStride", c_nop},
        {"nvnCommandBufferSetMemoryCallback", c_nop},
        {"nvnCommandBufferSetMemoryCallbackData", c_nop},
        {"nvnCommandBufferSetCommandMemoryCallbackEnabled", c_nop},
        {"nvnCommandBufferSetProgramSubroutines", c_nop},
        {"nvnCommandBufferSetShaderScratchMemory", c_nop},
        {"nvnCommandBufferBindBlendState", c_nop},
        {"nvnCommandBufferBindChannelMaskState", c_nop},
        {"nvnCommandBufferBindColorState", c_nop},
        {"nvnCommandBufferBindDepthStencilState", c_nop},
        {"nvnCommandBufferBindPolygonState", c_nop},
        {"nvnCommandBufferBindMultisampleState", c_nop},
        {"nvnCommandBufferBindVertexAttribState", c_nop},
        {"nvnCommandBufferBindVertexStreamState", c_nop},
        {"nvnCommandBufferBindProgram", c_nop},
        {"nvnCommandBufferBindTexture", c_nop},
        {"nvnCommandBufferBindTextures", c_nop},
        {"nvnCommandBufferBindTexturesDeferred", c_nop},
        {"nvnCommandBufferBindSeparateTexture", c_nop},
        {"nvnCommandBufferBindSeparateTextures", c_nop},
        {"nvnCommandBufferBindSeparateTexturesDeferred", c_nop},
        {"nvnCommandBufferBindSeparateSampler", c_nop},
        {"nvnCommandBufferBindSeparateSamplers", c_nop},
        {"nvnCommandBufferBindSeparateSamplersDeferred", c_nop},
        {"nvnCommandBufferBindUniformBuffer", c_nop},
        {"nvnCommandBufferBindUniformBuffers", c_nop},
        {"nvnCommandBufferBindUniformBuffersDeferred", c_nop},
        {"nvnCommandBufferBindStorageBuffer", c_nop},
        {"nvnCommandBufferBindStorageBuffers", c_nop},
        {"nvnCommandBufferBindStorageBuffersDeferred", c_nop},
        {"nvnCommandBufferBindVertexBuffer", c_nop},
        {"nvnCommandBufferBindVertexBuffers", c_nop},
        {"nvnCommandBufferBindImage", c_nop},
        {"nvnCommandBufferBindImages", c_nop},
        {"nvnCommandBufferBindImagesDeferred", c_nop},
        {"nvnCommandBufferDrawArrays", cmd_draw_arrays},
        {"nvnCommandBufferDrawElements", cmd_draw_elements},
        {"nvnCommandBufferDrawArraysInstanced", cmd_draw_arrays},
        {"nvnCommandBufferDrawElementsInstanced", cmd_draw_elements},
        {"nvnCommandBufferDrawElementsBaseVertex", cmd_draw_elements},
        {"nvnCommandBufferDrawArraysIndirect", c_nop},
        {"nvnCommandBufferDrawElementsIndirect", c_nop},
        {"nvnCommandBufferDrawTexture", c_nop},
        {"nvnCommandBufferDispatchCompute", c_nop},
        {"nvnCommandBufferDispatchComputeIndirect", c_nop},
        {"nvnCommandBufferBarrier", c_nop},
        {"nvnCommandBufferFenceSync", c_one},
        {"nvnCommandBufferWaitSync", c_nop},
        {"nvnCommandBufferCallCommands", c_nop},
        {"nvnCommandBufferCopyCommands", c_nop},
        {"nvnCommandBufferAddCommandMemory", c_nop},
        {"nvnCommandBufferAddControlMemory", c_nop},
        {"nvnCommandBufferGetCommandMemoryFree", c_zero},
        {"nvnCommandBufferGetCommandMemorySize", c_zero},
        {"nvnCommandBufferGetCommandMemoryUsed", c_zero},
        {"nvnCommandBufferGetControlMemoryFree", c_zero},
        {"nvnCommandBufferGetControlMemorySize", c_zero},
        {"nvnCommandBufferGetControlMemoryUsed", c_zero},
        {"nvnCommandBufferPushDebugGroup", c_nop},
        {"nvnCommandBufferPushDebugGroupStatic", c_nop},
        {"nvnCommandBufferPushDebugGroupDynamic", c_nop},
        {"nvnCommandBufferPopDebugGroup", c_nop},
        {"nvnCommandBufferPopDebugGroupId", c_nop},
        {"nvnCommandBufferInsertDebugMarker", c_nop},
        {"nvnCommandBufferInsertDebugMarkerStatic", c_nop},
        {"nvnCommandBufferInsertDebugMarkerDynamic", c_nop},
        {"nvnCommandBufferSetDebugLabel", c_nop},
        {"nvnCommandBufferDiscardColor", c_nop},
        {"nvnCommandBufferDiscardDepthStencil", c_nop},
        {"nvnCommandBufferSetRenderEnable", c_nop},
        {"nvnCommandBufferSetRenderEnableConditional", c_nop},
        {"nvnCommandBufferResetCounter", c_nop},
        {"nvnCommandBufferReportCounter", c_nop},
        {"nvnCommandBufferReportValue", c_nop},
        {"nvnCommandBufferSignalEvent", c_nop},
        {"nvnCommandBufferWaitEvent", c_nop},
        {"nvnCommandBufferSetDepthBounds", c_nop},
        {"nvnCommandBufferSetConservativeRasterEnable", c_nop},
        {"nvnCommandBufferSetConservativeRasterDilate", c_nop},
        {"nvnCommandBufferSetSubpixelPrecisionBias", c_nop},
        {"nvnCommandBufferSetViewportSwizzles", c_nop},
        {"nvnCommandBufferSetInnerTessellationLevels", c_nop},
        {"nvnCommandBufferSetOuterTessellationLevels", c_nop},
        {"nvnCommandBufferDownsample", c_nop},
        {"nvnCommandBufferDownsampleTextureView", c_nop},
        {"nvnCommandBufferTiledDownsample", c_nop},
        {"nvnCommandBufferTiledDownsampleTextureView", c_nop},
        {"nvnCommandBufferSetTiledCacheAction", c_nop},
        {"nvnCommandBufferSetTiledCacheTileSize", c_nop},
        {"nvnCommandBufferSaveZCullData", c_nop},
        {"nvnCommandBufferRestoreZCullData", c_nop},
        {"nvnCommandBufferSetStencilCullCriteria", c_nop},
        {"nvnCommandBufferResolveDepthBuffer", c_nop},
        {"nvnCommandBufferSetColorReductionEnable", c_nop},
        {"nvnCommandBufferSetColorReductionThresholds", c_nop},
        {"nvnCommandBufferBindCoverageModulationTable", c_nop},
        {"nvnCommandBufferSetZCullZF32CompressionEnable", c_nop},
        {"nvnCommandBufferSetAlphaRef", c_nop},
        {"nvnCommandBufferSetBlendColor", c_nop},
        {"nvnCommandBufferFinalize", c_nop},
        {"nvnCommandBufferBeginTransformFeedback", c_nop},
        {"nvnCommandBufferEndTransformFeedback", c_nop},
        {"nvnCommandBufferPauseTransformFeedback", c_nop},
        {"nvnCommandBufferResumeTransformFeedback", c_nop},
        {"nvnCommandBufferDrawTransformFeedback", c_nop},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
