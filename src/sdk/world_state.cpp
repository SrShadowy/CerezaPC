#include "../../SDK/gameplay/world.hpp"
#include "../../SDK/core/runtime.hpp"
#include "../../SDK/core/memory.hpp"
#include <cstdio>

namespace cereza::sdk {

namespace {

constexpr u64 KEY_CAP = 32;
constexpr u64 NAME_CAP = 64;

} // namespace

bool format_chapter_key(u32 chapter, char* out, u64 cap) noexcept {
    if (out == nullptr || cap == 0) {
        return false;
    }
    const int written = std::snprintf(out, static_cast<size_t>(cap),
                                     "CORE_CHAPTER_%02u", chapter);
    return written > 0 && static_cast<u64>(written) < cap;
}

bool format_map_key(u32 map_id, char* out, u64 cap) noexcept {
    if (out == nullptr || cap == 0) {
        return false;
    }
    const int written = std::snprintf(out, static_cast<size_t>(cap),
                                      "CORE_MAP_NAME_%04u", map_id);
    return written > 0 && static_cast<u64>(written) < cap;
}

WorldSnapshot read_world_state() noexcept {
    WorldSnapshot snapshot{};

    const u64 chapter_addr = runtime_resolve(GameAddress::WORLD_STATE);
    if (chapter_addr != 0 && read_guest_u32(chapter_addr, snapshot.chapter)) {
        snapshot.chapter_valid = true;
        (void)format_chapter_key(snapshot.chapter, snapshot.chapter_key, KEY_CAP);
    }

    const u64 map_id_addr = runtime_resolve(GameAddress::MAP_ID);
    if (map_id_addr != 0 && read_guest_u32(map_id_addr, snapshot.map_id)) {
        snapshot.map_id_valid = true;
        (void)format_map_key(snapshot.map_id, snapshot.map_key, KEY_CAP);
    }

    const u64 name_addr = runtime_resolve(GameAddress::MAP_NAME);
    if (name_addr != 0 && read_guest_cstring(name_addr, snapshot.map_name, NAME_CAP)) {
        snapshot.name_valid = snapshot.map_name[0] != '\0';
    }

    return snapshot;
}

} // namespace cereza::sdk
