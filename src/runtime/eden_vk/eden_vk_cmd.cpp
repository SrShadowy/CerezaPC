// CerezaPC Eden Vulkan Engine — Command Buffer Core Execution
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 450 lines.

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include "eden_vk_bridge.h"
#include "eden_vk_cmd.h"
#include "eden_vk_conv.hpp"
#include "eden_vk_state.hpp"
#include "guest_mem.h"

namespace Cereza::Eden {

namespace {
template <typename Fn>
void RecordOrRun(EdenCmdBuf* cmd, Fn&& fn) {
    if (cmd && cmd->recording) cmd->commands.push_back(std::forward<Fn>(fn));
    else fn();
}
} // namespace

EdenCmdBuf *CmdGet(uint64_t g) {
    if (g < 0x1000) return nullptr;
    if (rd32(g + 8) == K_NVN_CMD) {
        return reinterpret_cast<EdenCmdBuf*>(static_cast<uintptr_t>(rd64(g)));
    }
    EdenCmdBuf *cmd = new EdenCmdBuf();
    wr64(g, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(cmd)));
    wr32(g + 8, K_NVN_CMD);
    return cmd;
}

void CmdBegin(EdenCmdBuf* cmd) {
    if (!cmd) return;
    cmd->commands.clear();
    cmd->recording = true;
}

void CmdEnd(EdenCmdBuf* cmd) {
    if (!cmd) return;
    cmd->recording = false;
}

void CmdSubmit(EdenCmdBuf* cmd) {
    if (!cmd) return;
    auto& state = GetBridgeState();
    if (!state.initialized || !state.gpu) return;
    std::lock_guard<std::mutex> submit_guard(state.submit_lock);
    for (auto& fn : cmd->commands) fn();
    state.gpu->FlushCommands();
}

void CmdCallCommands(EdenCmdBuf* cmd, int count, const uint64_t* handles) {
    if (!handles || count <= 0) return;
    std::vector<uint64_t> hs(handles, handles + count);
    RecordOrRun(cmd, [hs]() {
        for (uint64_t h : hs) {
            EdenCmdBuf* sub = static_cast<EdenCmdBuf*>(hobj(h, K_NVN_CMD));
            if (!sub) continue;
            for (auto& fn : sub->commands) fn();
        }
    });
}

void CmdCopyCommands(EdenCmdBuf* cmd, int count, const uint64_t* handles) {
    if (!cmd || !cmd->recording || !handles || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        EdenCmdBuf* sub = static_cast<EdenCmdBuf*>(hobj(handles[i], K_NVN_CMD));
        if (!sub) continue;
        cmd->commands.insert(cmd->commands.end(), sub->commands.begin(), sub->commands.end());
    }
}

void CmdSetRenderTargets(EdenCmdBuf* cmd, int count, const uint64_t* rts,
                         const NvnVkTexView* cviews, const uint8_t* has_cv,
                         uint64_t depth_tex, const NvnVkTexView* dview) {
    int n = (rts && count > 0) ? std::min(count, 8) : 0;
    std::vector<uint64_t> rts_copy(rts ? rts : &depth_tex, (rts ? rts : &depth_tex) + n);
    std::vector<NvnVkTexView> cv_copy(n);
    std::vector<uint8_t> hcv_copy(n, 0);
    for (int i = 0; i < n; ++i) {
        if (cviews && has_cv && has_cv[i]) {
            cv_copy[i] = cviews[i];
            hcv_copy[i] = 1;
        }
    }
    NvnVkTexView dv_copy{};
    bool has_dv = (dview != nullptr);
    if (has_dv) dv_copy = *dview;

    RecordOrRun(cmd, [rts_copy, cv_copy, hcv_copy, depth_tex, dv_copy, has_dv]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        using DimCtrl = Tegra::Engines::Maxwell3D::Regs::TileMode::DimensionControl;
        using ZetaDim = Tegra::Engines::Maxwell3D::Regs::ZetaSize::DimensionControl;

        m3d.regs.rt_control.count.Assign(static_cast<u32>(rts_copy.size()));
        m3d.regs.rt_control.target0.Assign(0);
        m3d.regs.rt_control.target1.Assign(1);
        m3d.regs.rt_control.target2.Assign(2);
        m3d.regs.rt_control.target3.Assign(3);
        m3d.regs.rt_control.target4.Assign(4);
        m3d.regs.rt_control.target5.Assign(5);
        m3d.regs.rt_control.target6.Assign(6);
        m3d.regs.rt_control.target7.Assign(7);

        u32 max_w = 0, max_h = 0;
        for (size_t i = 0; i < 8; ++i) {
            BridgeTexture* bt = (i < rts_copy.size() && rts_copy[i] >= 0x1000)
                ? static_cast<BridgeTexture*>(hobj(rts_copy[i], K_NVN_TEX))
                : nullptr;
            if (!bt || !bt->gpu_addr) {
                m3d.regs.rt[i].address_high = 0;
                m3d.regs.rt[i].address_low = 0;
                m3d.regs.rt[i].format = Tegra::RenderTargetFormat::NONE;
                continue;
            }
            const NvnVkTexView* cv = (i < hcv_copy.size() && hcv_copy[i]) ? &cv_copy[i] : nullptr;
            int fmt = (cv && (cv->set & 4) && cv->format) ? cv->format : bt->format;
            int lvl = (cv && (cv->set & 1)) ? std::clamp<int>(cv->lvl0, 0, std::max(0, bt->levels - 1)) : 0;
            int lay0 = (cv && (cv->set & 2)) ? std::max(0, static_cast<int>(cv->lay0)) : 0;
            auto sub = ComputeTexSubresourceLayout(*bt, lvl);
            u32 rw = static_cast<u32>(std::max(1, bt->width >> lvl));
            u32 rh = static_cast<u32>(std::max(1, bt->height >> lvl));
            uint64_t rt_addr = bt->gpu_addr + (bt->is_linear ? static_cast<uint64_t>(lay0) * sub.layer_stride
                                                             : (bt->target == 2 ? 0ULL : sub.mip_offset));
            m3d.regs.rt[i].address_high = static_cast<u32>(rt_addr >> 32);
            m3d.regs.rt[i].address_low = static_cast<u32>(rt_addr & 0xFFFFFFFFu);
            m3d.regs.rt[i].format = NvnToRenderTargetFormat(fmt);
            if (bt->is_linear) {
                m3d.regs.rt[i].width = bt->stride > 0 ? bt->stride : rw * sub.bpb;
                m3d.regs.rt[i].height = rh;
                m3d.regs.rt[i].tile_mode.is_pitch_linear.Assign(1);
                m3d.regs.rt[i].tile_mode.dim_control.Assign(DimCtrl::DefineArraySize);
                m3d.regs.rt[i].depth.Assign(1);
                m3d.regs.rt[i].base_layer = 0;
            } else {
                int base_depth = (bt->target == 8 && bt->depth == 1) ? 6 : bt->depth;
                int rt_depth = (bt->target == 2) ? std::max(1, bt->depth >> lvl) : std::max(1, base_depth);
                m3d.regs.rt[i].width = rw;
                m3d.regs.rt[i].height = rh;
                m3d.regs.rt[i].tile_mode.block_width.Assign(bt->bw_log2);
                m3d.regs.rt[i].tile_mode.block_height.Assign(sub.bh_log2);
                m3d.regs.rt[i].tile_mode.block_depth.Assign(sub.bd_log2);
                m3d.regs.rt[i].tile_mode.is_pitch_linear.Assign(0);
                m3d.regs.rt[i].tile_mode.dim_control.Assign(
                    bt->target == 2 ? DimCtrl::DefineDepthSize : DimCtrl::DefineArraySize);
                m3d.regs.rt[i].depth.Assign(static_cast<u32>(rt_depth));
                m3d.regs.rt[i].base_layer = static_cast<u32>(lay0);
            }
            max_w = std::max(max_w, rw);
            max_h = std::max(max_h, rh);
        }

        BridgeTexture* dt = (depth_tex >= 0x1000)
            ? static_cast<BridgeTexture*>(hobj(depth_tex, K_NVN_TEX))
            : nullptr;
        if (dt && dt->gpu_addr) {
            int dfmt = (has_dv && (dv_copy.set & 4) && dv_copy.format) ? dv_copy.format : dt->format;
            int dlvl = (has_dv && (dv_copy.set & 1)) ? std::clamp<int>(dv_copy.lvl0, 0, std::max(0, dt->levels - 1)) : 0;
            int dlay0 = (has_dv && (dv_copy.set & 2)) ? std::max(0, static_cast<int>(dv_copy.lay0)) : 0;
            auto dsub = ComputeTexSubresourceLayout(*dt, dlvl);
            uint64_t daddr = dt->gpu_addr + static_cast<uint64_t>(dlay0) * dsub.layer_stride + dsub.mip_offset;
            u32 dw = static_cast<u32>(std::max(1, dt->width >> dlvl));
            u32 dh = static_cast<u32>(std::max(1, dt->height >> dlvl));
            m3d.regs.zeta_enable = 1;
            m3d.regs.zeta.address_high = static_cast<u32>(daddr >> 32);
            m3d.regs.zeta.address_low = static_cast<u32>(daddr & 0xFFFFFFFFu);
            m3d.regs.zeta.format = NvnToDepthFormat(dfmt);
            m3d.regs.zeta.tile_mode.block_width.Assign(dt->bw_log2);
            m3d.regs.zeta.tile_mode.block_height.Assign(dsub.bh_log2);
            m3d.regs.zeta.tile_mode.block_depth.Assign(dsub.bd_log2);
            m3d.regs.zeta.tile_mode.is_pitch_linear.Assign(dt->is_linear);
            m3d.regs.zeta.tile_mode.dim_control.Assign(DimCtrl::DefineArraySize);
            m3d.regs.zeta_size.width = dw;
            m3d.regs.zeta_size.height = dh;
            m3d.regs.zeta_size.depth.Assign(1);
            m3d.regs.zeta_size.dim_control.Assign(ZetaDim::ArraySizeIsOne);
            max_w = std::max(max_w, dw);
            max_h = std::max(max_h, dh);
        } else {
            m3d.regs.zeta_enable = 0;
        }
        if (max_w > 0 && max_h > 0) {
            m3d.regs.surface_clip.x.Assign(0);
            m3d.regs.surface_clip.y.Assign(0);
            m3d.regs.surface_clip.width.Assign(max_w);
            m3d.regs.surface_clip.height.Assign(max_h);
        }
        m3d.dirty.flags.set();
    });
}

void CmdClearColor(EdenCmdBuf* cmd, int index, float r, float g, float b, float a) {
    RecordOrRun(cmd, [index, r, g, b, a]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.clear_color = {r, g, b, a};
        m3d.regs.clear_surface.Z.Assign(0);
        m3d.regs.clear_surface.S.Assign(0);
        m3d.regs.clear_surface.R.Assign(1);
        m3d.regs.clear_surface.G.Assign(1);
        m3d.regs.clear_surface.B.Assign(1);
        m3d.regs.clear_surface.A.Assign(1);
        m3d.regs.clear_surface.RT.Assign(static_cast<u32>(index < 0 ? 0 : index));
        m3d.dirty.flags.set();
        m3d.draw_manager.Clear(m3d, 1);
    });
}

void CmdClearDepthStencil(EdenCmdBuf* cmd, float depth, int depthMask,
                          uint32_t stencil, uint32_t stencilMask) {
    RecordOrRun(cmd, [depth, depthMask, stencil, stencilMask]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.clear_depth = depth;
        m3d.regs.clear_stencil = stencil & 0xFFu;
        m3d.regs.clear_surface.Z.Assign(depthMask ? 1u : 0u);
        m3d.regs.clear_surface.S.Assign(stencilMask ? 1u : 0u);
        m3d.regs.clear_surface.R.Assign(0);
        m3d.regs.clear_surface.G.Assign(0);
        m3d.regs.clear_surface.B.Assign(0);
        m3d.regs.clear_surface.A.Assign(0);
        u32 saved_mask = m3d.regs.stencil_front_mask;
        if (stencilMask) m3d.regs.stencil_front_mask = stencilMask & 0xFFu;
        m3d.dirty.flags.set();
        m3d.draw_manager.Clear(m3d, 1);
        m3d.regs.stencil_front_mask = saved_mask;
    });
}

void CmdSetTexturePool(EdenCmdBuf* cmd, uint64_t pool_addr, uint32_t limit) {
    RecordOrRun(cmd, [pool_addr, limit]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        state.compute.tic_addr = pool_addr;
        state.compute.tic_limit = limit;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.tex_header.address_high = static_cast<u32>(pool_addr >> 32);
        m3d.regs.tex_header.address_low = static_cast<u32>(pool_addr & 0xFFFFFFFFu);
        m3d.regs.tex_header.limit = limit;
        m3d.dirty.flags.set();
    });
}

void CmdSetSamplerPool(EdenCmdBuf* cmd, uint64_t pool_addr, uint32_t limit) {
    RecordOrRun(cmd, [pool_addr, limit]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        state.compute.tsc_addr = pool_addr;
        state.compute.tsc_limit = limit;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.tex_sampler.address_high = static_cast<u32>(pool_addr >> 32);
        m3d.regs.tex_sampler.address_low = static_cast<u32>(pool_addr & 0xFFFFFFFFu);
        m3d.regs.tex_sampler.limit = limit;
        m3d.dirty.flags.set();
    });
}

void CmdBindProgram(EdenCmdBuf* cmd, uint64_t program_ptr, uint32_t stages) {
    RecordOrRun(cmd, [program_ptr, stages]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        using ST = Tegra::Engines::Maxwell3D::Regs::ShaderType;
        static constexpr ST st_lut[5] = {
            ST::VertexB, ST::Pixel, ST::Geometry,
            ST::TessellationInit, ST::Tessellation,
        };
        m3d.regs.program_region.address_high = static_cast<u32>(GUEST_BASE_ADDR >> 32);
        m3d.regs.program_region.address_low = static_cast<u32>(GUEST_BASE_ADDR & 0xFFFFFFFFu);
        BridgeProgram* bp = (program_ptr >= 0x1000)
            ? static_cast<BridgeProgram*>(hobj(program_ptr, K_NVN_PROG))
            : nullptr;

        for (int s = 0; s < 5; ++s) {
            if (stages != 0 && !(stages & (1u << s))) continue;
            size_t stage_idx = NvnToMaxwellStage(s);
            size_t pipe_idx = stage_idx + 1;
            if (bp && bp->stages[s].valid && bp->stages[s].code_addr >= GUEST_BASE_ADDR) {
                uint32_t offset = static_cast<uint32_t>(bp->stages[s].code_addr - GUEST_BASE_ADDR);
                m3d.regs.pipelines[pipe_idx].offset = offset;
                m3d.regs.pipelines[pipe_idx].program.Assign(st_lut[s]);
                m3d.regs.pipelines[pipe_idx].enable.Assign(1);
                auto& cb1 = m3d.state.shader_stages[stage_idx].const_buffers[1];
                if (bp->stages[s].cdata_addr && bp->stages[s].cdata_size) {
                    cb1.enabled = true;
                    cb1.address = bp->stages[s].cdata_addr;
                    cb1.size = bp->stages[s].cdata_size;
                    m3d.Rasterizer().BindGraphicsUniformBuffer(stage_idx, 1, cb1.address, cb1.size);
                } else {
                    cb1.enabled = false;
                    m3d.Rasterizer().DisableGraphicsUniformBuffer(stage_idx, 1);
                }
                EnsureCbuf2Bound(state, m3d, stage_idx);
            } else {
                m3d.regs.pipelines[pipe_idx].enable.Assign(0);
            }
        }
        if (stages == 0 || (stages & 0x20u)) {
            if (bp && bp->stages[5].valid && bp->stages[5].code_addr >= GUEST_BASE_ADDR) {
                state.compute.stage = bp->stages[5];
            } else {
                state.compute.stage.valid = false;
            }
        }
        m3d.regs.rasterize_enable = 1;
        m3d.dirty.flags.set();
    });
}

void CmdBindVertexBuffer(EdenCmdBuf* cmd, int index, uint64_t addr, uint64_t size, uint32_t stride) {
    RecordOrRun(cmd, [index, addr, size, stride]() {
        auto& state = GetBridgeState();
        if (!state.gpu || index < 0 || index >= 32) return;
        auto& m3d = state.gpu->Maxwell3D();
        if (stride > 0) m3d.regs.vertex_streams[index].stride.Assign(stride);
        if (addr != 0 && size > 0) {
            uint64_t clamped = std::min<uint64_t>(size, 0x03FFFFFFULL);
            uint64_t limit = addr + clamped - 1;
            m3d.regs.vertex_streams[index].enable.Assign(1);
            m3d.regs.vertex_streams[index].address_high = static_cast<u8>(addr >> 32);
            m3d.regs.vertex_streams[index].address_low = static_cast<u32>(addr & 0xFFFFFFFFu);
            m3d.regs.vertex_stream_limits[index].address_high = static_cast<u32>(limit >> 32);
            m3d.regs.vertex_stream_limits[index].address_low = static_cast<u32>(limit & 0xFFFFFFFFu);
        } else {
            m3d.regs.vertex_streams[index].enable.Assign(0);
            m3d.regs.vertex_streams[index].address_high = 0;
            m3d.regs.vertex_streams[index].address_low = 0;
            m3d.regs.vertex_stream_limits[index].address_high = 0;
            m3d.regs.vertex_stream_limits[index].address_low = 0;
        }
        m3d.dirty.flags.set();
    });
}

void CmdBindVertexAttribState(EdenCmdBuf* cmd, int count, const uint32_t* attribs) {
    std::vector<uint32_t> att_copy;
    if (attribs && count > 0) att_copy.assign(attribs, attribs + std::min(count, 32));
    RecordOrRun(cmd, [att_copy]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        for (size_t i = 0; i < 32; ++i) {
            if (i < att_copy.size()) {
                ConvertVertexAttrib(att_copy[i], m3d.regs.vertex_attrib_format[i]);
            } else {
                m3d.regs.vertex_attrib_format[i].hex = 0;
                m3d.regs.vertex_attrib_format[i].constant.Assign(1);
            }
        }
        m3d.dirty.flags.set();
    });
}

void CmdBindVertexStreamState(EdenCmdBuf* cmd, int count, const uint64_t* streams) {
    std::vector<uint64_t> str_copy;
    if (streams && count > 0) str_copy.assign(streams, streams + std::min(count, 32));
    RecordOrRun(cmd, [str_copy]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        for (size_t i = 0; i < str_copy.size() && i < 32; ++i) {
            uint32_t stride = static_cast<uint32_t>(str_copy[i] & 0xFFFFFFFFu);
            uint32_t divisor = static_cast<uint32_t>(str_copy[i] >> 32);
            m3d.regs.vertex_streams[i].stride.Assign(stride);
            m3d.regs.vertex_streams[i].frequency = divisor;
            m3d.regs.vertex_stream_instances.is_instanced[i] = (divisor != 0) ? 1u : 0u;
        }
        m3d.dirty.flags.set();
    });
}

void CmdDrawArrays(EdenCmdBuf* cmd, uint32_t mode, uint32_t first, uint32_t count,
                   uint32_t base_inst, uint32_t inst_count) {
    RecordOrRun(cmd, [mode, first, count, base_inst, inst_count]() {
        auto& state = GetBridgeState();
        if (!state.gpu || count == 0 || inst_count == 0) return;
        auto& m3d = state.gpu->Maxwell3D();
        auto topo = static_cast<Tegra::Engines::Maxwell3D::Regs::PrimitiveTopology>(mode);
        m3d.dirty.flags.set();
        m3d.draw_manager.DrawArray(m3d, topo, first, count, base_inst, inst_count);
    });
}

void CmdDrawElements(EdenCmdBuf* cmd, uint32_t mode, uint32_t type, uint32_t count,
                     uint64_t idx_addr, int32_t base_vertex,
                     uint32_t base_inst, uint32_t inst_count) {
    RecordOrRun(cmd, [mode, type, count, idx_addr, base_vertex, base_inst, inst_count]() {
        auto& state = GetBridgeState();
        if (!state.gpu || count == 0 || inst_count == 0 || idx_addr == 0) return;
        auto& m3d = state.gpu->Maxwell3D();
        auto topo = static_cast<Tegra::Engines::Maxwell3D::Regs::PrimitiveTopology>(mode);
        uint64_t elem_sz = (type == 0) ? 1u : (type == 1) ? 2u : 4u;
        uint64_t end_addr = idx_addr + static_cast<uint64_t>(count) * elem_sz;
        m3d.regs.index_buffer.start_addr_high = static_cast<u32>(idx_addr >> 32);
        m3d.regs.index_buffer.start_addr_low = static_cast<u32>(idx_addr & 0xFFFFFFFFu);
        m3d.regs.index_buffer.limit_addr_high = static_cast<u32>(end_addr >> 32);
        m3d.regs.index_buffer.limit_addr_low = static_cast<u32>(end_addr & 0xFFFFFFFFu);
        m3d.regs.index_buffer.format = static_cast<Tegra::Engines::Maxwell3D::Regs::IndexFormat>(type);
        m3d.regs.index_buffer.count = count;
        m3d.dirty.flags.set();
        m3d.draw_manager.DrawIndex(m3d, topo, 0, count,
                                   static_cast<u32>(base_vertex), base_inst, inst_count);
    });
}

} // namespace Cereza::Eden
