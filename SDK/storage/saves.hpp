#pragma once
#include <cstdint>
#include <string_view>
#include "../core/types.hpp"
#include "../core/memory.hpp"

namespace cereza::storage {

inline constexpr std::string_view PATH_GAMEDATA = "SAVE:/GameData";
inline constexpr std::string_view PATH_SLOTDATA = "SAVE:/SlotData_";

inline constexpr u64 SAVE_GAMEDATA_STR_OFFSET = 0x19bdedfULL;
inline constexpr u64 SAVE_SLOTDATA_STR_OFFSET = 0x19e4c4eULL;
inline constexpr u64 SAVE_HANDLER_FN_OFFSET   = 0x1541084ULL;

struct SaveSlotMetadata {
    u32 slot_index{0};
    u64 timestamp{0};
    u32 chapter{0};
    f32 play_time_seconds{0.0f};
    bool is_valid{false};
};

} // namespace cereza::storage
