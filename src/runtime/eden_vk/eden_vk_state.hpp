// CerezaPC Eden Vulkan Engine — Shared Internal State
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 120 lines.

#pragma once

#include <array>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "eden_vk_bridge.h"
#include "eden_vk_host.hpp"
#include "eden_vk_window.hpp"
#include "video_core/host1x/device_memory_manager.h"
#include "video_core/control/channel_state.h"
#include "video_core/memory_manager.h"
#include "video_core/renderer_base.h"
#include "guest_mem.h"

namespace Cereza::Eden {

inline constexpr uint32_t K_NVN_DEV   = 0x5645444e;
inline constexpr uint32_t K_NVN_TEX   = 0x5854564e;
inline constexpr uint32_t K_NVN_WIN   = 0x4e57564e;
inline constexpr uint32_t K_NVN_QUEUE = 0x5551564e;
inline constexpr uint32_t K_NVN_SYNC  = 0x5953564e;
inline constexpr uint32_t K_NVN_CMD   = 0x4443564e;
inline constexpr uint32_t K_NVN_PROG  = 0x5052564e;
inline constexpr uint32_t K_NVN_TPOOL = 0x5450564e;
inline constexpr uint32_t K_NVN_SPOOL = 0x5350564e;

inline constexpr uint64_t GUEST_BASE_ADDR = 0x7100000000ULL;
inline constexpr uint64_t CBUF2_ARENA_ADDR = 0x727F000000ULL;
inline constexpr size_t   CBUF2_STAGE_STRIDE = 1024;

inline void *hobj(uint64_t g, uint32_t kind) {
    return (g >= 0x1000 && rd32(g + 8) == kind) ? (void *)(uintptr_t)rd64(g) : nullptr;
}

struct BridgeTexture {
    int width{0}, height{0}, depth{1}, levels{1};
    int format{0}, target{1}, flags{0}, samples{1}, dsmode{0};
    uint64_t gpu_addr{0}, pool_guest{0}, offset{0};
    size_t size{0};
    uint32_t stride{0};
    uint8_t bh_log2{0}, bd_log2{0}, bw_log2{0}, is_linear{0};
    uint8_t swz[4]{2, 3, 4, 5};
};

struct BridgeShaderStage {
    uint64_t code_addr{0}, cdata_addr{0};
    uint32_t code_size{0}, cdata_size{0}, nvn_stage{0};
    uint32_t block_dim_x{1}, block_dim_y{1}, block_dim_z{1};
    uint32_t shared_alloc{0}, local_pos_alloc{0};
    bool valid{false};
};

struct BridgeComputeState {
    BridgeShaderStage stage{};
    uint64_t ubo_addr[15]{};
    uint64_t ubo_size[15]{};
    uint64_t ssbo_addr[16]{};
    uint64_t ssbo_size[16]{};
    uint64_t tic_addr{0}, tsc_addr{0};
    uint32_t tic_limit{0}, tsc_limit{0};
};

struct BridgeProgram {
    BridgeShaderStage stages[6];
};

struct BridgePool {
    uint64_t gpu_addr{0};
    uint32_t count{0};
};

struct BridgeWindow {
    int count{0}, num_active{0}, interval{1}, active_idx{0};
    int crop_x{0}, crop_y{0}, crop_w{0}, crop_h{0};
    BridgeTexture textures[8];
};

struct BridgeState {
    std::unique_ptr<VideoHost> host;
    std::unique_ptr<EmuWindowSDL3> emu_window;
    std::optional<Tegra::GPU> gpu;
    std::unique_ptr<Tegra::MemoryManager> memory_manager;
    std::shared_ptr<Tegra::Control::ChannelState> channel;
    Core::Asid asid{0};
    std::mutex lock;
    std::mutex submit_lock;
    uint64_t cbuf2_base{0};
    uint64_t cbuf2_handles[6][64]{};
    BridgeComputeState compute{};
    int window_origin_mode{1};
    int depth_mode{1};
    std::array<float, 16> depth_near{};
    std::array<float, 16> depth_far{};
    bool initialized{false};
};

BridgeState& GetBridgeState();

} // namespace Cereza::Eden
