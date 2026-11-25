// CerezaPC Eden Vulkan Engine — Host Context & Guest Memory Access
// Linux First: C++20, zero <windows.h> leakage. Budget: <= 120 lines.

#pragma once

#include <cstdint>
#include <cstring>
#include <memory>
#include <functional>

#include "common/common_types.h"
#include "common/guest_memory_access.h"
#include "video_core/host.h"
#include "video_core/host1x/host1x.h"
#include "video_core/gpu.h"

namespace Cereza::Eden {

class GuestMemory final : public Core::Memory::GuestMemoryAccess {
public:
    u8* GetPointerSilent(Common::ProcessAddress vaddr) override {
        return reinterpret_cast<u8*>(static_cast<uintptr_t>(vaddr.GetValue()));
    }
    u8* GetSpan(VAddr src_addr, std::size_t size) override {
        (void)size;
        return reinterpret_cast<u8*>(static_cast<uintptr_t>(src_addr));
    }
    bool ReadBlock(Common::ProcessAddress src, void* dest, std::size_t size) override {
        std::memcpy(dest, reinterpret_cast<const void*>(static_cast<uintptr_t>(src.GetValue())), size);
        return true;
    }
    bool ReadBlockUnsafe(Common::ProcessAddress src, void* dest, std::size_t size) override {
        return ReadBlock(src, dest, size);
    }
    bool WriteBlock(Common::ProcessAddress dest, const void* src, std::size_t size) override {
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(dest.GetValue())), src, size);
        return true;
    }
    bool WriteBlockUnsafe(Common::ProcessAddress dest, const void* src, std::size_t size) override {
        return WriteBlock(dest, src, size);
    }
    bool ZeroBlock(Common::ProcessAddress dest, std::size_t size) override {
        std::memset(reinterpret_cast<void*>(static_cast<uintptr_t>(dest.GetValue())), 0, size);
        return true;
    }
    void Write32(Common::ProcessAddress addr, u32 data) override {
        *reinterpret_cast<u32*>(static_cast<uintptr_t>(addr.GetValue())) = data;
    }
    void RasterizerMarkRegionCached(Common::ProcessAddress, u64, bool) override {}
};

class VideoHost final : public VideoCore::Host {
public:
    VideoHost() : host1x(*this) {}
    ~VideoHost() = default;

    bool IsPoweredOn() const override { return true; }
    Tegra::GPU& GPU() override { return *gpu; }
    Tegra::Host1x::Host1x& Host1x() override { return host1x; }
    const u8* DeviceMemoryBase() override {
        return reinterpret_cast<const u8*>(0x7100000000ULL);
    }
    Core::Memory::GuestMemoryAccess& ApplicationGuestMemory() override { return mem; }
    void RegisterHostThread() override {}
    void GatherGPUDirtyMemory(std::function<void(PAddr, size_t)>&) override {}
    u64 GPUTicks() override { return 0; }
    void EndGameFrame() override {}

    void SetGPU(Tegra::GPU* g) { gpu = g; }

private:
    Tegra::Host1x::Host1x host1x;
    GuestMemory mem;
    Tegra::GPU* gpu{nullptr};
};

} // namespace Cereza::Eden
