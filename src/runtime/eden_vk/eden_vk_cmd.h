// CerezaPC Eden Vulkan Engine — Command Buffer Execution Header
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 120 lines.

#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include "runtime_abi.h"
#include "../nvn_vk/nvn_vk_state.h"

typedef void (*ImportFn)(Ctx *c);

namespace Cereza::Eden {

struct EdenCmdBuf {
    bool recording{false};
    std::vector<std::function<void()>> commands;
};

EdenCmdBuf *CmdGet(uint64_t g);
void CmdBegin(EdenCmdBuf* cmd);
void CmdEnd(EdenCmdBuf* cmd);
void CmdSubmit(EdenCmdBuf* cmd);
void CmdCallCommands(EdenCmdBuf* cmd, int count, const uint64_t* handles);
void CmdCopyCommands(EdenCmdBuf* cmd, int count, const uint64_t* handles);
void CmdSetRenderTargets(EdenCmdBuf* cmd, int count, const uint64_t* color_textures,
                         const NvnVkTexView* color_views, const uint8_t* has_cviews,
                         uint64_t depth_texture, const NvnVkTexView* depth_view);
void CmdClearColor(EdenCmdBuf* cmd, int index, float r, float g, float b, float a);
void CmdClearDepthStencil(EdenCmdBuf* cmd, float depth, int depthMask, uint32_t stencil, uint32_t stencilMask);
void CmdSetTexturePool(EdenCmdBuf* cmd, uint64_t pool_addr, uint32_t limit);
void CmdSetSamplerPool(EdenCmdBuf* cmd, uint64_t pool_addr, uint32_t limit);
void CmdBindProgram(EdenCmdBuf* cmd, uint64_t program_ptr, uint32_t stages);
void CmdBindVertexBuffer(EdenCmdBuf* cmd, int index, uint64_t addr, uint64_t size, uint32_t stride);
void CmdBindVertexAttribState(EdenCmdBuf* cmd, int count, const uint32_t* attribs);
void CmdBindVertexStreamState(EdenCmdBuf* cmd, int count, const uint64_t* streams);
void CmdBindUniformBuffer(EdenCmdBuf* cmd, int stage, int index, uint64_t addr, uint64_t size);
void CmdBindUniformBuffersDeferred(EdenCmdBuf* cmd, int stage, int first, int count, uint64_t src_addr);
void CmdBindStorageBuffer(EdenCmdBuf* cmd, int stage, int index, uint64_t addr, uint64_t size);
void CmdBindStorageBuffersDeferred(EdenCmdBuf* cmd, int stage, int first, int count, uint64_t src_addr);
void CmdBindTexture(EdenCmdBuf* cmd, int stage, int index, uint64_t handle, int mode);
void CmdBindTextures(EdenCmdBuf* cmd, int stage, int first, int count, const uint64_t* handles, int mode);
void CmdBindTexturesDeferred(EdenCmdBuf* cmd, int stage, int first, int count, uint64_t src_addr, int mode);
void CmdDrawArrays(EdenCmdBuf* cmd, uint32_t mode, uint32_t first, uint32_t count, uint32_t base_inst, uint32_t inst_count);
void CmdDrawElements(EdenCmdBuf* cmd, uint32_t mode, uint32_t type, uint32_t count, uint64_t idx_addr, int32_t base_vertex, uint32_t base_inst, uint32_t inst_count);
void CmdUpdateUniformBuffer(EdenCmdBuf* cmd, uint64_t dst, uint64_t size, const void* data);
void CmdClearBuffer(EdenCmdBuf* cmd, uint64_t dst, uint64_t size, uint32_t val);
void CmdCopyBufferToBuffer(EdenCmdBuf* cmd, uint64_t src, uint64_t dst, uint64_t size);
void CmdDispatchCompute(EdenCmdBuf* cmd, uint32_t gx, uint32_t gy, uint32_t gz);

/* Fixed-function & rasterizer states (eden_vk_cmd_state.cpp) */
void CmdSetViewportIdx(EdenCmdBuf* cmd, int index, float x, float y, float w, float h);
void CmdSetScissorIdx(EdenCmdBuf* cmd, int index, int32_t x, int32_t y, int32_t w, int32_t h);
void CmdSetDepthRangeIdx(EdenCmdBuf* cmd, int index, float near_z, float far_z);
void CmdBindBlendState(EdenCmdBuf* cmd, const uint8_t state[8]);
void CmdBindColorState(EdenCmdBuf* cmd, const uint8_t state[4]);
void CmdBindChannelMaskState(EdenCmdBuf* cmd, uint32_t mask);
void CmdBindPolygonState(EdenCmdBuf* cmd, const uint8_t state[4]);
void CmdBindDepthStencilState(EdenCmdBuf* cmd, uint64_t state);
void CmdBindMultisampleState(EdenCmdBuf* cmd, const uint8_t state[24]);
void CmdSetBlendColor(EdenCmdBuf* cmd, const float col[4]);
void CmdSetAlphaRef(EdenCmdBuf* cmd, float ref);
void CmdSetStencilRef(EdenCmdBuf* cmd, int face, uint32_t ref);
void CmdSetStencilMask(EdenCmdBuf* cmd, int face, uint32_t mask);
void CmdSetStencilValueMask(EdenCmdBuf* cmd, int face, uint32_t mask);
void CmdSetLineWidth(EdenCmdBuf* cmd, float width);
void CmdSetDepthClamp(EdenCmdBuf* cmd, bool enable);
void CmdSetPolygonOffsetClamp(EdenCmdBuf* cmd, float factor, float units, float clamp);
void CmdSetPrimitiveRestart(EdenCmdBuf* cmd, bool enable, uint32_t index);
void CmdSetDepthBounds(EdenCmdBuf* cmd, bool enable, float min_z, float max_z);
void CmdSetWindowOriginMode(int mode);
void CmdSetDepthMode(int mode);
ImportFn EdenPickCmd(const char *name);

} // namespace Cereza::Eden
