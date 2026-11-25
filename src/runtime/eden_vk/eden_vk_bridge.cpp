// CerezaPC Eden Vulkan Engine — Engine Lifecycle & Presentation Bridge
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 300 lines.

#include "eden_vk_bridge.h"
#include "eden_vk_state.hpp"
#include "common/settings.h"
#include "video_core/video_core.h"
#include "video_core/framebuffer_config.h"

#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sys/mman.h>
#include "common/logging.h"

namespace Cereza::Eden {

static BridgeState s_bridge_state;

BridgeState& GetBridgeState() {
    return s_bridge_state;
}

} // namespace Cereza::Eden

using namespace Cereza::Eden;

extern "C" {

int eden_vk_init(SDL_Window *sdl_window) {
    auto& state = GetBridgeState();
    std::lock_guard<std::mutex> guard(state.lock);

    if (state.initialized) {
        return 1;
    }

    if (!sdl_window) {
        std::cerr << "eden_vk_init: invalid SDL window handle\n";
        return 0;
    }

    if (const char* log_env = std::getenv("CEREZA_EDEN_LOG"); log_env && *log_env) {
        Common::Log::Filter filter(Common::Log::Level::Warning);
        filter.ParseFilterString(log_env);
        Common::Log::Initialize();
        Common::Log::SetGlobalFilter(filter);
        Common::Log::SetColorConsoleBackendEnabled(true);
        Common::Log::Start();
    }

    // Configure Eden Vulkan settings
    Settings::values.renderer_backend.SetValue(Settings::RendererBackend::Vulkan);
    Settings::values.vulkan_device.SetValue(0);
    Settings::values.renderer_debug.SetValue(false);
    Settings::values.use_asynchronous_gpu_emulation.SetValue(false);
    Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_6Gb);

    try {
        state.host = std::make_unique<VideoHost>();
        state.emu_window = std::make_unique<EmuWindowSDL3>(sdl_window);

        VideoCore::CreateGPU(state.gpu, *state.emu_window, *state.host);
        if (!state.gpu) {
            std::cerr << "eden_vk_init: failed to create Eden GPU engine\n";
            return 0;
        }

        state.host->SetGPU(&*state.gpu);

        state.memory_manager = std::make_unique<Tegra::MemoryManager>(*state.host);

        state.channel = state.gpu->AllocateChannel();
        state.channel->memory_manager = state.memory_manager.get();

        state.gpu->InitChannel(*state.channel, 0x0100000000000000ULL);
        state.gpu->BindChannel(state.channel->bind_id);

        // Register guest process memory with Host1x SMMU
        state.asid = state.host->Host1x().MemoryManager().RegisterProcess(&state.host->ApplicationGuestMemory());

        // Pre-map guest code & data space (0x7100000000 - 0x7280000000, 6 GB)
        constexpr uint64_t GUEST_BASE = GUEST_BASE_ADDR;
        constexpr uint64_t GUEST_SIZE = 0x0180000000ULL;
        constexpr DAddr d_addr = 0;
        state.host->Host1x().MemoryManager().Map(d_addr, GUEST_BASE, GUEST_SIZE, state.asid, false);
        // A real kind: Eden's kind map treats INVALID as "not mapped", which made every storage buffer size 0
        // (StorageBufferBinding -> NULL_BINDING): the exposure compute wrote nowhere and the post pass read 0 (black).
        state.memory_manager->Map(GUEST_BASE, d_addr, GUEST_SIZE, Tegra::PTEKind::GENERIC_16BX2, true);

        // Allocate arena for cbuf 2 bindless texture handle tables inside pre-mapped guest GPU space
        void* arena = mmap(reinterpret_cast<void*>(CBUF2_ARENA_ADDR), 65536,
                           PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (arena != MAP_FAILED) {
            std::memset(arena, 0, 65536);
            state.cbuf2_base = CBUF2_ARENA_ADDR;
        } else {
            std::cerr << "eden_vk_init: mmap failed for cbuf2 arena at 0x"
                      << std::hex << CBUF2_ARENA_ADDR << std::dec << "\n";
            state.cbuf2_base = 0;
        }
        std::memset(state.cbuf2_handles, 0, sizeof(state.cbuf2_handles));

        // Configure Maxwell3D initial state matching NVN defaults
        using Regs = Tegra::Engines::Maxwell3D::Regs;
        auto& m3d = state.gpu->Maxwell3D();
        m3d.regs.rasterize_enable = 1;
        m3d.regs.viewport_scale_offset_enabled = 1;
        m3d.regs.bindless_texture_const_buffer_slot = 2;
        m3d.regs.blend_per_target_enabled = 1;
        m3d.regs.clear_control.use_scissor.Assign(1);
        m3d.regs.window_origin.mode.Assign(Regs::WindowOrigin::Mode::LowerLeft);
        m3d.regs.window_origin.flip_y.Assign(0);
        m3d.regs.depth_mode = Regs::DepthMode::MinusOneToOne;
        state.window_origin_mode = 0;
        state.depth_mode = 0;
        state.depth_near.fill(0.0f);
        state.depth_far.fill(1.0f);
        for (size_t i = 0; i < 16; ++i) {
            m3d.regs.viewport_transform[i].scale_z = 0.5f;
            m3d.regs.viewport_transform[i].translate_z = 0.5f;
        }
        if (state.cbuf2_base != 0) {
            for (size_t s = 0; s < 5; ++s) {
                uint64_t addr = state.cbuf2_base + s * CBUF2_STAGE_STRIDE;
                auto& cb2 = m3d.state.shader_stages[s].const_buffers[2];
                cb2.enabled = true;
                cb2.address = addr;
                cb2.size = CBUF2_STAGE_STRIDE;
                m3d.Rasterizer().BindGraphicsUniformBuffer(s, 2, addr, CBUF2_STAGE_STRIDE);
            }
        }
        m3d.dirty.flags.set();

        // Start Eden GPU thread & asynchronous execution
        state.gpu->Start();

        state.initialized = true;
        std::cout << "eden_vk: Eden Vulkan graphics engine initialized successfully\n";
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "eden_vk_init exception: " << ex.what() << "\n";
        return 0;
    }
}

void eden_vk_shutdown(void) {
    auto& state = GetBridgeState();
    std::lock_guard<std::mutex> guard(state.lock);

    if (!state.initialized) {
        return;
    }

    try {
        if (state.gpu) {
            state.gpu->NotifyShutdown();
        }
    } catch (...) {}

    state.channel.reset();
    state.memory_manager.reset();
    state.gpu.reset();
    state.emu_window.reset();
    state.host.reset();
    if (state.cbuf2_base != 0) {
        munmap(reinterpret_cast<void*>(state.cbuf2_base), 65536);
        state.cbuf2_base = 0;
    }
    state.initialized = false;
    std::cout << "eden_vk: Eden Vulkan graphics engine shut down\n";
}

int eden_vk_is_active(void) {
    return GetBridgeState().initialized ? 1 : 0;
}

void eden_vk_present_texture(uint64_t gpu_addr, int width, int height, int format) {
    auto& state = GetBridgeState();
    if (!state.initialized || !state.gpu) {
        return;
    }

    try {
        std::lock_guard<std::mutex> submit_guard(state.submit_lock);
        DAddr d_addr = (gpu_addr >= GUEST_BASE_ADDR)
            ? static_cast<DAddr>(gpu_addr - GUEST_BASE_ADDR)
            : static_cast<DAddr>(gpu_addr);

        Tegra::FramebufferConfig config{};
        config.address = d_addr;
        config.offset = 0;
        config.width = static_cast<u32>(width > 0 ? width : 1280);
        config.height = static_cast<u32>(height > 0 ? height : 720);
        config.stride = config.width;
        if (format >= 0x99 && format <= 0x9c) {
            config.pixel_format = Service::android::PixelFormat::Bgra8888;
        } else if (format == 0x3c || format == 0x95) {
            config.pixel_format = Service::android::PixelFormat::Rgb565;
        } else {
            config.pixel_format = Service::android::PixelFormat::Rgba8888;
        }
        config.transform_flags = Service::android::BufferTransformFlags::Unset;
        config.crop_rect = {0, 0, static_cast<int>(config.width), static_cast<int>(config.height)};
        config.blending = Tegra::BlendMode::Opaque;

        std::vector<Tegra::FramebufferConfig> layers;
        layers.push_back(std::move(config));

        static int shot_target = []() {
            const char* e = std::getenv("CEREZA_SHOT_FRAME");
            return (e && *e) ? std::atoi(e) : 0;
        }();
        static int shot_every = []() {   // CEREZA_SHOT_EVERY=N: one capture every N frames, <path>.<frame>.ppm
            const char* e = std::getenv("CEREZA_SHOT_EVERY");
            return (e && *e) ? std::atoi(e) : 0;
        }();
        static int frame_seq = 0;
        ++frame_seq;
        static int exit_frame = []() {   // CEREZA_EXIT_FRAME=N: test tool, the run ends after frame N
            const char* e = std::getenv("CEREZA_EXIT_FRAME");
            return (e && *e) ? std::atoi(e) : 0;
        }();
        if (exit_frame > 0 && frame_seq > exit_frame) {
            std::fflush(stdout);
            std::_Exit(0);
        }
        std::vector<uint8_t> shot_buf;
        uint32_t sw = config.width, sh = config.height;
        bool periodic = shot_every > 0 && frame_seq % shot_every == 0;
        if ((shot_target > 0 && frame_seq == shot_target) || periodic) {
            shot_buf.resize(static_cast<size_t>(sw) * sh * 4u, 0);
            Layout::FramebufferLayout layout = Layout::DefaultFrameLayout(sw, sh);
            state.gpu->Renderer().RequestScreenshot(
                shot_buf.data(), [](bool) {}, layout);
        }

        state.gpu->Renderer().Composite(layers);

        if (!shot_buf.empty()) {
            const char* out_path = std::getenv("CEREZA_SHOT_PATH");
            std::string path = out_path && *out_path ? out_path : "/tmp/cereza_shot.ppm";
            if (periodic) path += "." + std::to_string(frame_seq) + ".ppm";
            std::ofstream out(path, std::ios::binary);
            out << "P6\n" << sw << " " << sh << "\n255\n";
            for (size_t p = 0; p + 3 < shot_buf.size(); p += 4) {
                char rgb[3] = {static_cast<char>(shot_buf[p + 2]),
                               static_cast<char>(shot_buf[p + 1]),
                               static_cast<char>(shot_buf[p])};
                out.write(rgb, 3);
            }
        }
    } catch (const std::exception& ex) {
        std::cerr << "eden_vk_present_texture exception: " << ex.what() << "\n";
    }
}

void eden_vk_notify_cpu_write(uint64_t addr, uint64_t size) {
    auto& state = GetBridgeState();
    if (!state.initialized || !state.memory_manager || !size) {
        return;
    }
    if (addr < GUEST_BASE_ADDR || addr + size > 0x7300000000ULL) {
        return;
    }
    state.memory_manager->InvalidateRegion(addr, size);
}

void eden_vk_flush_cache(uint64_t addr, uint64_t size) {
    auto& state = GetBridgeState();
    if (!state.initialized || !state.memory_manager) {
        return;
    }
    state.memory_manager->FlushRegion(addr, size);
}

void eden_vk_map_memory(uint64_t cpu_addr, uint64_t size) {
    auto& state = GetBridgeState();
    if (!state.initialized || !state.memory_manager || !size) {
        return;
    }
    if (cpu_addr < 0x7100000000ULL || cpu_addr + size > 0x7300000000ULL) {
        return;
    }
    if (cpu_addr + size <= 0x7280000000ULL) {
        return;
    }
    std::lock_guard<std::mutex> guard(state.lock);
    uint64_t d_addr = cpu_addr - 0x7100000000ULL;
    state.host->Host1x().MemoryManager().Map(d_addr, cpu_addr, size, state.asid, false);
    state.memory_manager->Map(cpu_addr, d_addr, size, Tegra::PTEKind::GENERIC_16BX2, true);
}

} // extern "C"
