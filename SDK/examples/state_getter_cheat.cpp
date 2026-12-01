// Example: reading and writing in-game values through the C++ mini-SDK.
//
// Not part of the build. It shows the pattern for a getter (read a value to display or log) and a
// "cheat" (write a value into guest memory). Copy it into your own module and call
// InGameCheats::tick() once per frame.
//
// Addresses never live in code. Capture them from the environment on your machine, e.g.:
//   CEREZA_STATE_ADDRS="cereza_health=0x...;item_count=0x..."
// (docs/sdk_game_state_analysis.md explains how they were found). A slot that was not captured is
// simply "not ready": every call below then returns false/nullopt and does nothing.
//
// Syntax check: g++ -std=c++20 -fsyntax-only -I SDK SDK/examples/state_getter_cheat.cpp
#include <cstdint>
#include <cstdio>
#include <optional>

#include "cereza_sdk.hpp"

namespace example {

using cereza::GameAddress;
namespace sdk = cereza::sdk;

// One 32-bit value in guest memory, found through a GameAddress slot.
// Guest addresses are real addresses of this process, so a plain pointer is enough.
class GuestU32 {
public:
    explicit GuestU32(GameAddress id) : id_(id) {}

    [[nodiscard]] std::optional<std::uint32_t> get() const {
        const std::uint32_t* p = locate();
        if (p == nullptr) {
            return std::nullopt;
        }
        return *p;
    }

    bool set(std::uint32_t value) const {
        std::uint32_t* p = locate();
        if (p == nullptr) {
            return false;
        }
        *p = value;
        return true;
    }

private:
    [[nodiscard]] std::uint32_t* locate() const {
        if (!sdk::runtime_is_ready(id_)) {
            return nullptr;
        }
        const cereza::u64 vaddr = sdk::runtime_resolve(id_);
        if (!sdk::runtime_probe(vaddr, sizeof(std::uint32_t))) {
            return nullptr;
        }
        return reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(vaddr));
    }

    GameAddress id_;
};

class InGameCheats {
public:
    // Getter: the high-level snapshot, with one *_valid flag per field.
    static void print_state() {
        const cereza::GameStateSnapshot s = sdk::read_game_state();
        if (s.health_valid) {
            std::printf("health (half-petals): %.0f\n", s.cereza_health);
        }
        if (s.items_valid) {
            std::printf("items: %u\n", s.item_count);
        }
    }

    // Cheat: keep Cereza at full health (10 half-petals) and log the state every 600 frames.
    // The game also keeps derived copies of health for the HUD; the source address is the one
    // that sticks.
    void tick() {
        constexpr std::uint32_t kFullHealth = 10;
        constexpr std::uint32_t kLogEveryFrames = 600;

        health_.set(kFullHealth);
        if (++frame_ % kLogEveryFrames == 0) {
            print_state();
        }
    }

private:
    GuestU32 health_{GameAddress::CEREZA_HEALTH};
    std::uint32_t frame_{0};
};

}  // namespace example
