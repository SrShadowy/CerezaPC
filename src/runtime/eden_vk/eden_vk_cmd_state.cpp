// CerezaPC Eden Vulkan Engine — Command Buffer Fixed-Function & Viewport State
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 300 lines.

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <utility>

#include "eden_vk_cmd.h"
#include "eden_vk_conv.hpp"
#include "eden_vk_state.hpp"

namespace Cereza::Eden {

namespace {
template <typename Fn>
void RecordOrRun(EdenCmdBuf* cmd, Fn&& fn) {
    if (cmd && cmd->recording) {
        cmd->commands.push_back(std::forward<Fn>(fn));
    } else {
        fn();
    }
}

void ApplyDepthZTransform(Tegra::Engines::Maxwell3D& m3d, const BridgeState& state, int i) {
    float n = state.depth_near[static_cast<size_t>(i)];
    float f = state.depth_far[static_cast<size_t>(i)];
    if (state.depth_mode == 1) {
        m3d.regs.viewport_transform[i].scale_z = f - n;
        m3d.regs.viewport_transform[i].translate_z = n;
    } else {
        m3d.regs.viewport_transform[i].scale_z = 0.5f * (f - n);
        m3d.regs.viewport_transform[i].translate_z = 0.5f * (f + n);
    }
}
} // namespace

void CmdSetWindowOriginMode(int mode) {
    auto& state = GetBridgeState();
    int prev = state.window_origin_mode;
    state.window_origin_mode = mode;
    static int logged = 0;
    if (logged++ < 2) {
        std::cout << "eden_vk: SetWindowOriginMode(" << mode << ")\n";
    }
    if (!state.gpu) return;
    auto& m3d = state.gpu->Maxwell3D();
    using Mode = Tegra::Engines::Maxwell3D::Regs::WindowOrigin::Mode;
    m3d.regs.window_origin.mode.Assign(mode == 1 ? Mode::UpperLeft : Mode::LowerLeft);
    if (prev != mode) {
        for (int i = 0; i < 16; ++i) {
            m3d.regs.viewport_transform[i].scale_y = -m3d.regs.viewport_transform[i].scale_y;
        }
    }
    m3d.dirty.flags.set();
}

void CmdSetDepthMode(int mode) {
    auto& state = GetBridgeState();
    state.depth_mode = mode;
    static int logged = 0;
    if (logged++ < 2) {
        std::cout << "eden_vk: SetDepthMode(" << mode << ")\n";
    }
    if (!state.gpu) return;
    auto& m3d = state.gpu->Maxwell3D();
    using DM = Tegra::Engines::Maxwell3D::Regs::DepthMode;
    m3d.regs.depth_mode = (mode == 1) ? DM::ZeroToOne : DM::MinusOneToOne;
    for (int i = 0; i < 16; ++i) {
        ApplyDepthZTransform(m3d, state, i);
    }
    m3d.dirty.flags.set();
}

void CmdSetViewportIdx(EdenCmdBuf* cmd, int index, float x, float y, float w, float h) {
    RecordOrRun(cmd, [index, x, y, w, h]() {
        auto& state = GetBridgeState();
        if (!state.gpu || index < 0 || index >= 16) return;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.viewports[index].x.Assign(static_cast<u32>(std::max(0.0f, x)));
        m3d.regs.viewports[index].y.Assign(static_cast<u32>(std::max(0.0f, y)));
        m3d.regs.viewports[index].width.Assign(static_cast<u32>(std::max(0.0f, w)));
        m3d.regs.viewports[index].height.Assign(static_cast<u32>(std::max(0.0f, h)));
        float sy = (state.window_origin_mode == 1) ? (-h * 0.5f) : (h * 0.5f);
        m3d.regs.viewport_transform[index].scale_x = w * 0.5f;
        m3d.regs.viewport_transform[index].scale_y = sy;
        m3d.regs.viewport_transform[index].translate_x = x + w * 0.5f;
        m3d.regs.viewport_transform[index].translate_y = y + h * 0.5f;
        ApplyDepthZTransform(m3d, state, index);
        m3d.regs.viewport_scale_offset_enabled = 1;
        m3d.dirty.flags.set();
    });
}

void CmdSetScissorIdx(EdenCmdBuf* cmd, int index, int32_t x, int32_t y, int32_t w, int32_t h) {
    RecordOrRun(cmd, [index, x, y, w, h]() {
        auto& state = GetBridgeState();
        if (!state.gpu || index < 0 || index >= 16) return;
        auto& m3d = state.gpu->Maxwell3D();
        int32_t max_x = x + (w > 0 ? w : 0);
        int32_t max_y = y + (h > 0 ? h : 0);
        m3d.regs.scissor_test[index].enable = 1;
        m3d.regs.scissor_test[index].min_x.Assign(static_cast<u32>(std::clamp(x, 0, 0xFFFF)));
        m3d.regs.scissor_test[index].max_x.Assign(static_cast<u32>(std::clamp(max_x, 0, 0xFFFF)));
        m3d.regs.scissor_test[index].min_y.Assign(static_cast<u32>(std::clamp(y, 0, 0xFFFF)));
        m3d.regs.scissor_test[index].max_y.Assign(static_cast<u32>(std::clamp(max_y, 0, 0xFFFF)));
        m3d.dirty.flags.set();
    });
}

void CmdSetDepthRangeIdx(EdenCmdBuf* cmd, int index, float near_z, float far_z) {
    RecordOrRun(cmd, [index, near_z, far_z]() {
        auto& state = GetBridgeState();
        if (!state.gpu || index < 0 || index >= 16) return;
        auto& m3d = state.gpu->Maxwell3D();
        state.depth_near[static_cast<size_t>(index)] = near_z;
        state.depth_far[static_cast<size_t>(index)] = far_z;
        m3d.regs.viewports[index].depth_range_near = near_z;
        m3d.regs.viewports[index].depth_range_far = far_z;
        ApplyDepthZTransform(m3d, state, index);
        m3d.dirty.flags.set();
    });
}

void CmdBindBlendState(EdenCmdBuf* cmd, const uint8_t state[8]) {
    if (!state) return;
    std::array<uint8_t, 8> copy{};
    std::memcpy(copy.data(), state, 8);
    RecordOrRun(cmd, [copy]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyBlendState(m3d, copy.data());
        m3d.dirty.flags.set();
    });
}

void CmdBindColorState(EdenCmdBuf* cmd, const uint8_t state[4]) {
    if (!state) return;
    std::array<uint8_t, 4> copy{};
    std::memcpy(copy.data(), state, 4);
    RecordOrRun(cmd, [copy]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyColorState(m3d, copy.data());
        m3d.dirty.flags.set();
    });
}

void CmdBindChannelMaskState(EdenCmdBuf* cmd, uint32_t mask) {
    RecordOrRun(cmd, [mask]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyChannelMaskState(m3d, mask);
        m3d.dirty.flags.set();
    });
}

void CmdBindPolygonState(EdenCmdBuf* cmd, const uint8_t state[4]) {
    if (!state) return;
    std::array<uint8_t, 4> copy{};
    std::memcpy(copy.data(), state, 4);
    RecordOrRun(cmd, [copy]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyPolygonState(m3d, copy.data());
        m3d.dirty.flags.set();
    });
}

void CmdBindDepthStencilState(EdenCmdBuf* cmd, uint64_t ds) {
    RecordOrRun(cmd, [ds]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyDepthStencilState(m3d, ds);
        m3d.dirty.flags.set();
    });
}

void CmdBindMultisampleState(EdenCmdBuf* cmd, const uint8_t state[24]) {
    if (!state) return;
    std::array<uint8_t, 24> copy{};
    std::memcpy(copy.data(), state, 24);
    RecordOrRun(cmd, [copy]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        ApplyMultisampleState(m3d, copy.data());
        m3d.dirty.flags.set();
    });
}

void CmdSetBlendColor(EdenCmdBuf* cmd, const float col[4]) {
    if (!col) return;
    std::array<float, 4> c{col[0], col[1], col[2], col[3]};
    RecordOrRun(cmd, [c]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.blend_color = {c[0], c[1], c[2], c[3]};
        m3d.dirty.flags.set();
    });
}

void CmdSetAlphaRef(EdenCmdBuf* cmd, float ref) {
    RecordOrRun(cmd, [ref]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.alpha_test_ref = ref;
        m3d.dirty.flags.set();
    });
}

void CmdSetStencilRef(EdenCmdBuf* cmd, int face, uint32_t ref) {
    RecordOrRun(cmd, [face, ref]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        if (face & 1) m3d.regs.stencil_front_ref = ref & 0xFFu;
        if (face & 2) m3d.regs.stencil_back_ref = ref & 0xFFu;
        m3d.dirty.flags.set();
    });
}

void CmdSetStencilMask(EdenCmdBuf* cmd, int face, uint32_t mask) {
    RecordOrRun(cmd, [face, mask]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        if (face & 1) m3d.regs.stencil_front_mask = mask & 0xFFu;
        if (face & 2) m3d.regs.stencil_back_mask = mask & 0xFFu;
        m3d.dirty.flags.set();
    });
}

void CmdSetStencilValueMask(EdenCmdBuf* cmd, int face, uint32_t mask) {
    RecordOrRun(cmd, [face, mask]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        if (face & 1) m3d.regs.stencil_front_func_mask = mask & 0xFFu;
        if (face & 2) m3d.regs.stencil_back_func_mask = mask & 0xFFu;
        m3d.dirty.flags.set();
    });
}

void CmdSetLineWidth(EdenCmdBuf* cmd, float width) {
    RecordOrRun(cmd, [width]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.line_width_aliased = width;
        m3d.regs.line_width_smooth = width;
        m3d.dirty.flags.set();
    });
}

void CmdSetDepthClamp(EdenCmdBuf* cmd, bool enable) {
    RecordOrRun(cmd, [enable]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        using GC = Tegra::Engines::Maxwell3D::Regs::ViewportClipControl::GeometryClip;
        m3d.regs.viewport_clip_control.pixel_min_z.Assign(enable ? 1u : 0u);
        m3d.regs.viewport_clip_control.pixel_max_z.Assign(enable ? 1u : 0u);
        m3d.regs.viewport_clip_control.geometry_clip.Assign(
            enable ? GC::FrustumXY : GC::FrustumXYZ);
        m3d.dirty.flags.set();
    });
}

void CmdSetPolygonOffsetClamp(EdenCmdBuf* cmd, float factor, float units, float clamp) {
    RecordOrRun(cmd, [factor, units, clamp]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.slope_scale_depth_bias = factor;
        m3d.regs.depth_bias = units * 2.0f;
        m3d.regs.depth_bias_clamp = clamp;
        m3d.dirty.flags.set();
    });
}

void CmdSetPrimitiveRestart(EdenCmdBuf* cmd, bool enable, uint32_t index) {
    RecordOrRun(cmd, [enable, index]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.primitive_restart.enabled = enable ? 1u : 0u;
        m3d.regs.primitive_restart.index = index;
        m3d.dirty.flags.set();
    });
}

void CmdSetDepthBounds(EdenCmdBuf* cmd, bool enable, float min_z, float max_z) {
    RecordOrRun(cmd, [enable, min_z, max_z]() {
        auto& st = GetBridgeState();
        if (!st.gpu) return;
        auto& m3d = st.gpu->Maxwell3D();
        m3d.regs.depth_bounds_enable = enable ? 1u : 0u;
        m3d.regs.depth_bounds[0] = min_z;
        m3d.regs.depth_bounds[1] = max_z;
        m3d.dirty.flags.set();
    });
}

} // namespace Cereza::Eden
