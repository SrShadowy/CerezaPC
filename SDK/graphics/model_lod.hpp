#pragma once
#include <cstdint>
#include "../core/types.hpp"

// Model detail (graphics.ini model_lod). The game draws each model at a level of detail picked per view by its model
// LOD selector; the selector takes a "forced level": below 0 it picks by distance (with a cross-fade, and no level past
// the last distance), at 0 or above it uses that level. docs/re_notes.md, "LOD de modelos".

namespace cereza {

// Values of the game_model_lod ABI variable (the PC menu changes it while the game runs).
enum class ModelDetail : u32 {
    GAME    = 1,   // the game's own levels by distance, as on the console
    HIGHEST = 2    // every model at its finest level, at any distance
};

inline constexpr i32 MODEL_LOD_BY_DISTANCE = -1;   // the forced level the game passes when distance decides
inline constexpr i32 MODEL_LOD_FINEST      = 0;

namespace sdk {

// The forced level to give the selector: the game's own value, or the finest level when HIGHEST and the game let
// distance decide. Pure (no guest memory): called for every model of every view, every frame.
[[nodiscard]] i32 model_lod_forced_level(ModelDetail detail, i32 game_level) noexcept;

// ModelDetail from the game_model_lod variable (0 or unknown: GAME) and its name for logs.
[[nodiscard]] ModelDetail model_detail_from_abi(u32 value) noexcept;
[[nodiscard]] const char* model_detail_name(ModelDetail detail) noexcept;

// The selector's address in main's .text, found by its first instructions (symbols.toml model_lod_selector_sig);
// 0 = not found. The first call searches, later calls return the same address.
[[nodiscard]] u64 find_model_lod_selector() noexcept;

// Diagnostics: the model manager every model instance points to, and its per-frame forced level (the main loop sets
// it to -1 every frame, so writing it from outside the frame does not hold; the selector's caller reads it).
[[nodiscard]] u64 get_model_manager_vaddr() noexcept;
[[nodiscard]] bool read_model_manager_forced_level(i32& out_level) noexcept;

} // namespace sdk
} // namespace cereza
