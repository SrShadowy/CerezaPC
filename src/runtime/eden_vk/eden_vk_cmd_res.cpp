// CerezaPC Eden Vulkan Engine — Resource, Descriptor & DMA Command Execution
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 300 lines.

#include <algorithm>
#include <cstring>
#include <iostream>
#include <utility>
#include <vector>

#include "eden_vk_bridge.h"
#include "eden_vk_cmd.h"
#include "eden_vk_conv.hpp"
#include "eden_vk_state.hpp"
#include "guest_mem.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/textures/decoders.h"

namespace Cereza::Eden {

namespace {
template <typename Fn>
void RecordOrRun(EdenCmdBuf* cmd, Fn&& fn) {
    if (cmd && cmd->recording) cmd->commands.push_back(std::forward<Fn>(fn));
    else fn();
}

void WriteTexHandle(BridgeState& state, Tegra::Engines::Maxwell3D& m3d,
                    int nvn_stage, int index, uint64_t handle, int mode) {
    int limit = (mode == 3) ? 8 : 64;
    if (nvn_stage < 0 || nvn_stage >= 6 || index < 0 || index >= limit) return;
    if (state.cbuf2_base == 0) return;
    size_t stage_idx = NvnToMaxwellStage(nvn_stage);
    uint32_t base_off = (mode == 3) ? 288u : 32u;
    uint64_t slot_addr = state.cbuf2_base + stage_idx * CBUF2_STAGE_STRIDE + base_off +
                         static_cast<uint64_t>(index) * 8u;
    uint32_t* ptr = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(slot_addr));
    uint32_t cur = ptr[0];
    uint32_t raw = static_cast<uint32_t>(handle & 0xFFFFFFFFu);
    if (mode == 1) cur = (cur & ~0xFFFFFu) | (raw & 0xFFFFFu);
    else if (mode == 2) cur = (cur & 0xFFFFFu) | (raw & 0xFFF00000u);
    else cur = raw;
    ptr[0] = cur;
    ptr[1] = 0;
    if (mode != 3) state.cbuf2_handles[stage_idx][static_cast<size_t>(index)] = cur;
    if (stage_idx < 5) EnsureCbuf2Bound(state, m3d, stage_idx);
    eden_vk_notify_cpu_write(slot_addr, 8);
}

void WriteSsboDesc(BridgeState& state, Tegra::Engines::Maxwell3D& m3d,
                   int nvn_stage, int index, uint64_t addr, uint64_t size) {
    if (nvn_stage < 0 || nvn_stage >= 6 || index < 0 || index >= 16) return;
    if (state.cbuf2_base == 0) return;
    uint32_t sz32 = static_cast<uint32_t>(size);
    uint32_t zero = 0;
    if (nvn_stage == 5) {
        uint64_t desc_addr = state.cbuf2_base + 0x3000u + 0x310u + static_cast<uint64_t>(index) * 16u;
        uint8_t* ptr = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(desc_addr));
        std::memcpy(ptr, &addr, 8);
        std::memcpy(ptr + 8, &sz32, 4);
        std::memcpy(ptr + 12, &zero, 4);
        state.compute.ssbo_addr[index] = addr;
        state.compute.ssbo_size[index] = size;
        eden_vk_notify_cpu_write(desc_addr, 16);
        return;
    }
    size_t stage_idx = NvnToMaxwellStage(nvn_stage);
    uint64_t cbuf0_addr = state.cbuf2_base + 0x2000u;
    uint64_t desc_addr = cbuf0_addr + 0x110u + stage_idx * 0x100u +
                         static_cast<uint64_t>(index) * 16u;
    uint8_t* ptr = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(desc_addr));
    std::memcpy(ptr, &addr, 8);
    std::memcpy(ptr + 8, &sz32, 4);
    std::memcpy(ptr + 12, &zero, 4);
    auto& cb0 = m3d.state.shader_stages[stage_idx].const_buffers[0];
    if (!cb0.enabled || cb0.address != cbuf0_addr) {
        cb0.enabled = true;
        cb0.address = cbuf0_addr;
        cb0.size = 0x800;
        m3d.Rasterizer().BindGraphicsUniformBuffer(stage_idx, 0, cbuf0_addr, 0x800);
    }
    eden_vk_notify_cpu_write(desc_addr, 16);
}

void BindComputeUbo(BridgeState& state, int index, uint64_t addr, uint64_t size) {
    if (index < 0 || index >= 15) return;
    state.compute.ubo_addr[index] = addr;
    state.compute.ubo_size[index] = size;
    if (state.cbuf2_base == 0) return;
    uint64_t desc_addr = state.cbuf2_base + 0x3000u + 0x210u + static_cast<uint64_t>(index) * 16u;
    uint8_t* ptr = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(desc_addr));
    uint32_t sz32 = static_cast<uint32_t>(size), zero = 0;
    std::memcpy(ptr, &addr, 8);
    std::memcpy(ptr + 8, &sz32, 4);
    std::memcpy(ptr + 12, &zero, 4);
    eden_vk_notify_cpu_write(desc_addr, 16);
}

void ApplyUboSlot(Tegra::Engines::Maxwell3D& m3d, size_t stage_idx,
                  uint32_t hw_slot, uint64_t addr, uint64_t size) {
    auto& buffer = m3d.state.shader_stages[stage_idx].const_buffers[hw_slot];
    if (addr != 0 && size > 0) {
        buffer.enabled = true;
        buffer.address = addr;
        buffer.size = static_cast<u32>(size);
        m3d.Rasterizer().BindGraphicsUniformBuffer(stage_idx, hw_slot, addr, static_cast<u32>(size));
    } else {
        buffer.enabled = false;
        m3d.Rasterizer().DisableGraphicsUniformBuffer(stage_idx, hw_slot);
    }
}
} // namespace

void EnsureCbuf2Bound(BridgeState& state, Tegra::Engines::Maxwell3D& m3d, size_t stage_idx) {
    if (state.cbuf2_base == 0 || stage_idx >= 5) return;
    auto& cb2 = m3d.state.shader_stages[stage_idx].const_buffers[2];
    uint64_t addr = state.cbuf2_base + stage_idx * CBUF2_STAGE_STRIDE;
    if (!cb2.enabled || cb2.address != addr) {
        cb2.enabled = true;
        cb2.address = addr;
        cb2.size = CBUF2_STAGE_STRIDE;
        m3d.Rasterizer().BindGraphicsUniformBuffer(stage_idx, 2, addr, CBUF2_STAGE_STRIDE);
    }
}

void CmdBindUniformBuffer(EdenCmdBuf* cmd, int stage, int index, uint64_t addr, uint64_t size) {
    RecordOrRun(cmd, [stage, index, addr, size]() {
        auto& state = GetBridgeState();
        if (!state.gpu || index < 0 || stage < 0 || stage >= 6) return;
        if (stage == 5) {
            BindComputeUbo(state, index, addr, size);
            return;
        }
        uint32_t hw_slot = static_cast<uint32_t>(index) + 3u;
        if (hw_slot >= 18) return;
        ApplyUboSlot(state.gpu->Maxwell3D(), NvnToMaxwellStage(stage), hw_slot, addr, size);
    });
}

void CmdBindUniformBuffersDeferred(EdenCmdBuf* cmd, int stage, int first,
                                   int count, uint64_t src_addr) {
    if (!src_addr || count <= 0) return;
    RecordOrRun(cmd, [stage, first, count, src_addr]() {
        auto& state = GetBridgeState();
        if (!state.gpu || stage < 0 || stage >= 6) return;
        auto& m3d = state.gpu->Maxwell3D();
        size_t stage_idx = NvnToMaxwellStage(stage);
        for (int i = 0; i < count; ++i) {
            uint64_t addr = rd64(src_addr + static_cast<uint64_t>(i) * 16u);
            uint64_t size = rd64(src_addr + static_cast<uint64_t>(i) * 16u + 8u);
            if (stage == 5) {
                BindComputeUbo(state, first + i, addr, size);
                continue;
            }
            uint32_t hw_slot = static_cast<uint32_t>(first + i) + 3u;
            if (hw_slot >= 18) break;
            ApplyUboSlot(m3d, stage_idx, hw_slot, addr, size);
        }
    });
}

void CmdBindStorageBuffer(EdenCmdBuf* cmd, int stage, int index, uint64_t addr, uint64_t size) {
    RecordOrRun(cmd, [stage, index, addr, size]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        WriteSsboDesc(state, state.gpu->Maxwell3D(), stage, index, addr, size);
    });
}

void CmdBindStorageBuffersDeferred(EdenCmdBuf* cmd, int stage, int first,
                                   int count, uint64_t src_addr) {
    if (!src_addr || count <= 0) return;
    RecordOrRun(cmd, [stage, first, count, src_addr]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        for (int i = 0; i < count; ++i) {
            uint64_t addr = rd64(src_addr + static_cast<uint64_t>(i) * 16u);
            uint64_t size = rd64(src_addr + static_cast<uint64_t>(i) * 16u + 8u);
            WriteSsboDesc(state, m3d, stage, first + i, addr, size);
        }
    });
}

void CmdBindTexture(EdenCmdBuf* cmd, int stage, int index, uint64_t handle, int mode) {
    RecordOrRun(cmd, [stage, index, handle, mode]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        WriteTexHandle(state, state.gpu->Maxwell3D(), stage, index, handle, mode);
    });
}

void CmdBindTextures(EdenCmdBuf* cmd, int stage, int first, int count,
                     const uint64_t* handles, int mode) {
    if (!handles || count <= 0) return;
    std::vector<uint64_t> hs(handles, handles + std::min(count, 64));
    RecordOrRun(cmd, [stage, first, hs, mode]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        for (size_t i = 0; i < hs.size(); ++i) {
            WriteTexHandle(state, m3d, stage, first + static_cast<int>(i), hs[i], mode);
        }
    });
}

void CmdBindTexturesDeferred(EdenCmdBuf* cmd, int stage, int first, int count,
                             uint64_t src_addr, int mode) {
    if (!src_addr || count <= 0) return;
    RecordOrRun(cmd, [stage, first, count, src_addr, mode]() {
        auto& state = GetBridgeState();
        if (!state.gpu) return;
        auto& m3d = state.gpu->Maxwell3D();
        int n = std::min(count, 64);
        for (int i = 0; i < n; ++i) {
            WriteTexHandle(state, m3d, stage, first + i,
                           rd64(src_addr + static_cast<uint64_t>(i) * 8u), mode);
        }
    });
}

void CmdUpdateUniformBuffer(EdenCmdBuf* cmd, uint64_t dst, uint64_t size, const void* data) {
    if (!dst || !size || !data) return;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    std::memcpy(bytes.data(), data, bytes.size());
    RecordOrRun(cmd, [dst, bytes = std::move(bytes)]() {
        auto& state = GetBridgeState();
        if (!state.memory_manager) return;
        state.memory_manager->WriteBlock(dst, bytes.data(), bytes.size());
    });
}

void CmdClearBuffer(EdenCmdBuf* cmd, uint64_t dst, uint64_t size, uint32_t val) {
    if (!dst || size < 4) return;
    RecordOrRun(cmd, [dst, size, val]() {
        auto& state = GetBridgeState();
        if (!state.gpu || !state.memory_manager) return;
        auto& m3d = state.gpu->Maxwell3D();
        if (!m3d.Rasterizer().AccessAccelerateDMA().BufferClear(dst, size / 4u, val)) {
            std::vector<uint32_t> fill(static_cast<size_t>(size / 4u), val);
            state.memory_manager->WriteBlock(dst, fill.data(), fill.size() * 4u);
        }
    });
}

void CmdCopyBufferToBuffer(EdenCmdBuf* cmd, uint64_t src, uint64_t dst, uint64_t size) {
    if (!src || !dst || !size) return;
    RecordOrRun(cmd, [src, dst, size]() {
        auto& state = GetBridgeState();
        if (!state.gpu || !state.memory_manager) return;
        auto& m3d = state.gpu->Maxwell3D();
        if (!m3d.Rasterizer().AccessAccelerateDMA().BufferCopy(src, dst, size)) {
            state.memory_manager->CopyBlock(dst, src, size);
        }
    });
}

void CmdDispatchCompute(EdenCmdBuf* cmd, uint32_t gx, uint32_t gy, uint32_t gz) {
    if (!gx || !gy || !gz) return;
    RecordOrRun(cmd, [gx, gy, gz]() {
        auto& state = GetBridgeState();
        auto& cs = state.compute;
        if (!state.gpu || !state.host || !cs.stage.valid || state.cbuf2_base == 0) return;
        if (cs.stage.code_addr < GUEST_BASE_ADDR) return;
        static int logged = 0;
        if (logged++ < 2) {
            std::cout << "eden_vk: DispatchCompute(" << gx << ", " << gy << ", " << gz
                      << ") wg=(" << cs.stage.block_dim_x << "," << cs.stage.block_dim_y
                      << "," << cs.stage.block_dim_z << ") smem=" << cs.stage.shared_alloc << "\n";
        }
        auto& kc = state.gpu->KeplerCompute();
        auto& m3d = state.gpu->Maxwell3D();
        Tegra::Engines::KeplerCompute::LaunchParams qmd{};
        qmd.program_start = static_cast<u32>(cs.stage.code_addr - GUEST_BASE_ADDR);
        qmd.linked_tsc.Assign(0);
        qmd.grid_dim_x.Assign(gx);
        qmd.grid_dim_y.Assign(gy);
        qmd.grid_dim_z.Assign(gz);
        qmd.block_dim_x.Assign(std::max(1u, cs.stage.block_dim_x));
        qmd.block_dim_y.Assign(std::max(1u, cs.stage.block_dim_y));
        qmd.block_dim_z.Assign(std::max(1u, cs.stage.block_dim_z));
        qmd.shared_alloc.Assign(cs.stage.shared_alloc & 0x3FFFFu);
        qmd.local_pos_alloc.Assign(cs.stage.local_pos_alloc & 0xFFFFFu);

        auto set_cbuf = [&](size_t slot, uint64_t addr, uint32_t sz, uint32_t& mask) {
            if (!addr || !sz) return;
            qmd.const_buffer_config[slot].address_low = static_cast<u32>(addr & 0xFFFFFFFFu);
            qmd.const_buffer_config[slot].address_high.Assign(static_cast<u32>((addr >> 32) & 0xFFu));
            qmd.const_buffer_config[slot].size.Assign(std::min<u32>(sz, 0x1FFFFu));
            mask |= (1u << slot);
        };
        uint32_t mask = 0;
        set_cbuf(0, state.cbuf2_base + 0x3000u, 0x500u, mask);
        set_cbuf(1, cs.stage.cdata_addr, cs.stage.cdata_size, mask);
        set_cbuf(2, state.cbuf2_base + 5u * CBUF2_STAGE_STRIDE, CBUF2_STAGE_STRIDE, mask);
        for (size_t k = 0; k < 5; ++k) set_cbuf(3u + k, cs.ubo_addr[k], static_cast<u32>(cs.ubo_size[k]), mask);
        qmd.const_buffer_enable_mask.Assign(mask);

        uint64_t qmd_addr = state.cbuf2_base + 0x4000u;
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(qmd_addr)), &qmd, sizeof(qmd));
        kc.regs.code_loc.address_high = static_cast<u32>(GUEST_BASE_ADDR >> 32);
        kc.regs.code_loc.address_low = static_cast<u32>(GUEST_BASE_ADDR & 0xFFFFFFFFu);
        kc.regs.tex_cb_index = 2;
        uint64_t tic_a = cs.tic_addr ? cs.tic_addr : m3d.regs.tex_header.Address();
        uint32_t tic_l = cs.tic_addr ? cs.tic_limit : m3d.regs.tex_header.limit;
        uint64_t tsc_a = cs.tsc_addr ? cs.tsc_addr : m3d.regs.tex_sampler.Address();
        uint32_t tsc_l = cs.tsc_addr ? cs.tsc_limit : m3d.regs.tex_sampler.limit;
        kc.regs.tic.address_high = static_cast<u32>(tic_a >> 32);
        kc.regs.tic.address_low = static_cast<u32>(tic_a & 0xFFFFFFFFu);
        kc.regs.tic.limit = tic_l;
        kc.regs.tsc.address_high = static_cast<u32>(tsc_a >> 32);
        kc.regs.tsc.address_low = static_cast<u32>(tsc_a & 0xFFFFFFFFu);
        kc.regs.tsc.limit = tsc_l;
        kc.regs.launch_desc_loc.address = static_cast<u32>(qmd_addr >> 8);
        kc.CallMethod(*state.host, KEPLER_COMPUTE_REG_INDEX(launch), 1, true);
    });
}

void WriteTextureTexels(BridgeTexture& tex, const NvnVkTexView* view, const int32_t region[6],
                        const void* data, int64_t row_stride, int64_t img_stride) {
    if (!tex.gpu_addr || !region || !data) return;
    int lvl = (view && (view->set & 1)) ? std::clamp<int>(view->lvl0, 0, std::max(0, tex.levels - 1)) : 0;
    int base_lay = (view && (view->set & 2)) ? std::max(0, static_cast<int>(view->lay0)) : 0;
    auto sub = ComputeTexSubresourceLayout(tex, lvl);
    uint32_t ox = static_cast<uint32_t>(std::max(0, region[0]) / sub.bw);
    uint32_t oy = static_cast<uint32_t>(std::max(0, region[1]) / sub.bh);
    uint32_t ex = (region[3] > 0) ? static_cast<uint32_t>((region[3] + sub.bw - 1) / sub.bw) : sub.wb;
    uint32_t ey = (region[4] > 0) ? static_cast<uint32_t>((region[4] + sub.bh - 1) / sub.bh) : sub.hb;
    if (ox >= sub.wb || oy >= sub.hb) return;
    ex = std::min(ex, sub.wb - ox);
    ey = std::min(ey, sub.hb - oy);
    int slices = std::max(1, region[5]);
    size_t in_row = (row_stride > 0) ? static_cast<size_t>(row_stride) : static_cast<size_t>(ex) * sub.bpb;
    size_t in_img = (img_stride > 0) ? static_cast<size_t>(img_stride) : in_row * ey;
    if (tex.is_linear) {
        size_t stride_b = tex.stride > 0 ? tex.stride : static_cast<size_t>(sub.wb) * sub.bpb;
        for (int s = 0; s < slices; ++s) {
            const auto* src = static_cast<const uint8_t*>(data) + static_cast<size_t>(s) * in_img;
            uint64_t slice_addr = tex.gpu_addr + static_cast<uint64_t>(base_lay + region[2] + s) * sub.layer_stride;
            for (uint32_t r = 0; r < ey; ++r) {
                std::memcpy(reinterpret_cast<void*>(slice_addr + (oy + r) * stride_b + ox * sub.bpb),
                            src + r * in_row, ex * sub.bpb);
            }
            eden_vk_notify_cpu_write(slice_addr + oy * stride_b, ey * stride_b);
        }
        return;
    }
    if (tex.target == 2 && region[2] == 0 && ox == 0 && oy == 0 && ey == sub.hb) {
        uint64_t dst_addr = tex.gpu_addr + sub.mip_offset;
        size_t total_in = in_img * static_cast<size_t>(slices);
        Tegra::Texture::SwizzleSubrect(
            {reinterpret_cast<uint8_t*>(dst_addr), sub.mip_size},
            {static_cast<const uint8_t*>(data), total_in},
            sub.bpb, sub.wb, sub.hb, static_cast<uint32_t>(slices), 0, 0, ex,
            ey * static_cast<uint32_t>(slices), sub.bh_log2, sub.bd_log2, static_cast<uint32_t>(in_row));
        eden_vk_notify_cpu_write(dst_addr, sub.mip_size);
        return;
    }
    for (int s = 0; s < slices; ++s) {
        const auto* src = static_cast<const uint8_t*>(data) + static_cast<size_t>(s) * in_img;
        uint64_t dst_addr = tex.gpu_addr + static_cast<uint64_t>(base_lay + region[2] + s) * sub.layer_stride + sub.mip_offset;
        Tegra::Texture::SwizzleSubrect(
            {reinterpret_cast<uint8_t*>(dst_addr), sub.mip_size},
            {src, in_row * ey},
            sub.bpb, sub.wb, sub.hb, 1u, ox, oy, ex, ey,
            sub.bh_log2, 0u, static_cast<uint32_t>(in_row));
        eden_vk_notify_cpu_write(dst_addr, sub.mip_size);
    }
}

} // namespace Cereza::Eden
